"""Compare the DLL's HUD list against the original list and row machine code."""

import argparse
import ctypes as c
from dataclasses import dataclass
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64
from unicorn.x86_const import (
    UC_X86_REG_R13, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def rounded(value):
    return c.c_float(value).value


class Module(c.Structure):
    _fields_ = [("id", c.c_uint32), ("category", c.c_int32), ("changed", c.c_uint64),
                ("enabled", c.c_uint8), ("listed", c.c_uint8), ("name", c.c_char_p),
                ("alternate", c.c_char_p), ("suffix", c.c_char_p), ("key", c.c_char_p),
                ("color", c.c_uint32), ("detail", c.c_uint32)]


class Input(c.Structure):
    _fields_ = [("size", c.c_uint32), ("hide", c.c_uint32), ("now", c.c_uint64),
                ("anchor", c.c_float), ("scale", c.c_float), ("color", c.c_uint32),
                ("rounded", c.c_uint8), ("alternate", c.c_uint8), ("suffix", c.c_uint8),
                ("keys", c.c_uint8), ("modules", c.POINTER(Module)), ("count", c.c_size_t)]


Width = c.CFUNCTYPE(c.c_float, c.c_void_p, c.c_char_p, c.c_float)
Height = c.CFUNCTYPE(c.c_float, c.c_void_p, c.c_float)


class Font(c.Structure):
    _fields_ = [("size", c.c_uint32), ("context", c.c_void_p), ("width", Width), ("height", Height)]


class Shape(c.Structure):
    _fields_ = [(name, c.c_float) for name in ("x", "y", "w", "h", "r")] + [
        (name, c.c_uint8) for name in ("all_corners", "ordinary_mask", "post_color")]


class Text(c.Structure):
    _fields_ = [("label", c.c_char_p), ("x", c.c_float), ("y", c.c_float),
                ("size", c.c_float), ("color", c.c_uint32)]


class Row(c.Structure):
    _fields_ = [("shape", Shape), ("id", c.c_uint32), ("labels", Text * 3), ("count", c.c_size_t)]


class Extent(c.Structure):
    _fields_ = [("count", c.c_size_t), ("height", c.c_float), ("width", c.c_float)]


@dataclass
class Case:
    # width, enabled, elapsed, category, listed for each directory entry
    entries: list
    mask: int = 0
    corners: int = 0
    extras: bool = False
    alternate: bool = False
    anchor: float = 205.75
    now: int = 1000
    scale: float = 1
    line: float = 10.25
    missing_extras: bool = False
    keys: bool | None = None

    @property
    def show_keys(self):
        return self.extras if self.keys is None else self.keys

    def has_suffix(self, index):
        return not self.missing_extras or index % 2 == 0

    def has_key(self, index):
        return not self.missing_extras or index % 3 != 0

    def data(self, index):
        _, enabled, elapsed, category, visible = self.entries[index]
        suffix = f"S{index}".encode() if self.has_suffix(index) else None
        key = f"K{index}".encode() if self.has_key(index) else None
        if self.alternate:
            suffix = suffix.lower() if suffix else None
            key = key.lower() if key else None
        return Module(index + 1, category, (self.now - elapsed) % (1 << 64), enabled, visible,
                      f"M{index}".encode(), f"A{index}".encode(), suffix,
                      key, 0 if index % 2 else 0xFFAABBCC,
                      0 if index % 3 else 0xFF224466)

    def width(self, text):
        index = int(text[1:])
        original = self.entries[index][0]
        return rounded({b"M": original, b"A": original + 1, b"S": 7.25, b"K": 4.5}[text[:1].upper()])

    def line_at(self, size):
        return rounded(self.line if size == rounded(self.scale * 10) else self.line - 1.25)


class Client:
    def __init__(self, path):
        self.dll = c.CDLL(str(path.resolve()))
        self.lib = self.dll.opendrip_build_hud_list
        self.lib.argtypes = (c.POINTER(Input), c.POINTER(Font), c.POINTER(Row), c.c_size_t, c.POINTER(Extent))

    def run(self, case):
        items = (Module * len(case.entries))(*(case.data(index) for index in range(len(case.entries))))
        args = Input(c.sizeof(Input), case.mask, case.now, case.anchor, case.scale, 0xFF3388CC,
                     case.corners, case.alternate, case.extras, case.show_keys, items, len(items))
        font = Font(c.sizeof(Font), None, Width(lambda _, text, size: case.width(text)),
                    Height(lambda _, size: case.line_at(size)))
        rows, extent = (Row * len(items))(), Extent()
        assert self.lib(c.byref(args), c.byref(font), rows, len(rows), c.byref(extent)) == 0
        result = []
        for row in rows[:extent.count]:
            position = tuple(bits(getattr(row.shape, name)) for name in ("x", "y", "w", "h", "r"))
            labels = [(label.label, bits(label.x), bits(label.y), bits(label.size), label.color)
                      for label in row.labels[:row.count]]
            result.append((row.id, position, labels))
        return bits(extent.width), bits(extent.height), result


class Sample:
    base = 0x600000
    context = base + 0x1000
    hud = base + 0x2000
    config = base + 0x3000
    font = base + 0x4000
    rows = base + 0x5000
    module_vtable = base + 0x6000
    modules = base + 0x10000
    measured = base + 0x40000
    stack = base + 0x58008
    exit = base + 0x60000
    height_entry = base + 0x60010
    copy_entry = base + 0x60020

    def __init__(self, data):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        pages = {*range(0x88000, 0x95000, 0x1000), 0x4000, 0x3D000, 0x3E000, 0x422000,
                 0x42D000, 0x464000, 0x465000, 0x46A000, 0x46B000, 0x48D000, 0x49E000}
        for page in pages:
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        self.cpu.mem_map(self.base, 0x61000)
        self.put("Q", 0x465688, self.base)
        self.put("Q", self.base, self.config)
        self.put("Q", 0x4651F0, self.font + 8)
        self.put("3Q", self.font, self.font + 0x100, self.font, 0)
        self.put("Q", self.font + 0x120, self.height_entry)
        self.put("Q", self.font + 0x148, self.exit + 0x30)
        self.put("Q", self.module_vtable + 0x18, self.exit + 0x40)
        for index, slot in enumerate((0x48DA18, 0x48D9E0, 0x48DC08, 0x48DC10, 0x49E580), 5):
            self.put("Q", slot, self.exit + index * 0x10)
        self.put("Q", 0x48DBC8, self.copy_entry)
        for address, callback in {
            0x3DA90: self.snapshot, 0x4226E0: self.free,
            0x42D170: self.pow, 0x42DBF0: self.modulo, self.height_entry: self.line,
            self.copy_entry: self.copy, 0x464420: self.strlen, 0x92BE0: self.row,
            0x92D90: self.label, self.exit + 0x30: self.width, self.exit + 0x40: self.suffix,
            self.exit + 0x50: self.map_key, self.exit + 0x60: self.key_name,
            self.exit + 0x70: self.lower, self.exit + 0x80: self.upper, self.exit + 0x90: self.format_key,
        }.items():
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def reg(self, name):
        return self.cpu.reg_read(name)

    def set(self, name, value):
        self.cpu.reg_write(name, value)

    def string(self, address):
        return bytes(self.cpu.mem_read(address, 16)).split(b"\0", 1)[0]

    def stack_arg(self, fmt, ordinal):
        return self.get(fmt, self.reg(UC_X86_REG_RSP) + 0x28 + ordinal * 8)[0]

    def snapshot(self, *_):
        start = self.rows
        end = start + 8 * len(self.case.entries)
        target = self.reg(UC_X86_REG_RCX)
        self.put("3Q", target, start, end, end)
        self.set(UC_X86_REG_RAX, target)

    def free(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.rows

    def width(self, *_):
        text = self.string(self.reg(UC_X86_REG_RDX))
        size = bits(rounded(self.case.scale * 10) - (1 if text[:1].upper() in (b"S", b"K") else 0))
        assert self.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF == size
        assert self.reg(UC_X86_REG_R9) == 0x7FFFFFFF
        self.set(UC_X86_REG_XMM0, bits(self.case.width(text)))

    def suffix(self, *_):
        index = (self.reg(UC_X86_REG_RCX) - self.modules) // 256
        self.set(UC_X86_REG_RAX, int(self.case.has_suffix(index)))

    def map_key(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 0
        self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RCX))

    def key_name(self, *_):
        index = (self.reg(UC_X86_REG_RCX) >> 16) - 32
        assert 0 <= index < len(self.case.entries)
        assert self.reg(UC_X86_REG_R8) == 50
        if not self.case.has_key(index):
            self.set(UC_X86_REG_RAX, 0)
            return
        text = f"k{index}".encode()
        self.cpu.mem_write(self.reg(UC_X86_REG_RDX), text + b"\0")
        self.set(UC_X86_REG_RAX, len(text))

    def lower(self, *_):
        self.set(UC_X86_REG_RAX, bytes((self.reg(UC_X86_REG_RCX),)).lower()[0])

    def upper(self, *_):
        self.set(UC_X86_REG_RAX, bytes((self.reg(UC_X86_REG_RCX),)).upper()[0])

    def format_key(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 52
        template = self.string(self.reg(UC_X86_REG_R8))
        text = template % self.string(self.reg(UC_X86_REG_R9))
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), text + b"\0")
        self.set(UC_X86_REG_RAX, 0)

    def pow(self, *_):
        x, y = [struct.unpack("<d", (self.reg(reg) & ((1 << 64) - 1)).to_bytes(8, "little"))[0]
                for reg in (UC_X86_REG_XMM0, UC_X86_REG_XMM1)]
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<d", math.pow(x, y)), "little"))

    def modulo(self, *_):
        x, y = [struct.unpack("<f", (self.reg(reg) & 0xFFFFFFFF).to_bytes(4, "little"))[0]
                for reg in (UC_X86_REG_XMM0, UC_X86_REG_XMM1)]
        self.set(UC_X86_REG_XMM0, bits(math.fmod(x, y)))

    def line(self, *_):
        size = struct.unpack("<f", (self.reg(UC_X86_REG_XMM1) & 0xFFFFFFFF).to_bytes(4, "little"))[0]
        self.set(UC_X86_REG_XMM0, bits(self.case.line_at(size)))

    def copy(self, *_):
        dst, size, src = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        self.cpu.mem_write(dst, bytes(self.cpu.mem_read(src, size)))
        self.set(UC_X86_REG_RAX, 0)

    def strlen(self, *_):
        self.set(UC_X86_REG_RAX, len(self.string(self.reg(UC_X86_REG_RCX))))

    def row(self, *_):
        x, y = (self.reg(reg) & 0xFFFFFFFF for reg in (UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        w, h, r = (self.stack_arg("I", i) for i in range(3))
        assert self.stack_arg("I", 3) == bits(3)
        self.output.append(((x, y, w, h, r), []))
        self.put("QQ", self.reg(UC_X86_REG_RCX), self.hud + 0x200, 0)

    def label(self, *_):
        x = self.reg(UC_X86_REG_XMM3) & 0xFFFFFFFF
        text = self.string(self.reg(UC_X86_REG_R8))
        y, size, color = (self.stack_arg("I", i) for i in range(3))
        self.output[-1][1].append((text, x, y, size, color))
        self.put("QQ", self.reg(UC_X86_REG_RCX), 0, 0)

    def run(self, case):
        self.output, self.case = [], case
        self.put("Q", self.context + 0x50, case.now)
        self.put("f", self.config + 0x644, case.scale)
        self.put("3f", self.config + 0x648, 51 / 255, 136 / 255, 204 / 255)
        self.put("2B", self.config + 0x635, case.extras, case.show_keys)
        self.put("7B", self.config + 0x637, *(bool(case.mask & (1 << i)) for i in range(4)),
                 case.corners, 0, case.alternate)
        self.put("3Q", self.hud + 0x130, self.measured, self.measured, self.measured + 256 * 88)
        self.put("Q", self.hud + 0x180, self.hud + 0x690)
        self.put("Q", self.hud + 0x698, self.hud + 0x6a0)
        self.cpu.mem_write(self.hud + 0x6a0, b"%s\0")
        for index in range(len(case.entries)):
            data = case.data(index)
            module = self.modules + index * 256
            self.put("Q", self.rows + index * 8, module)
            self.put("Q", module, self.module_vtable)
            self.put("Q", module + 8, module + 0xA0)
            self.put("Q", module + 0xA8, module + 0xB0)
            self.put("Q", module + 0x18, module + 0xC0)
            self.put("Q", module + 0x78, data.changed)
            self.put("I", module + 0x80, index + 32)
            self.put("2B", module + 0x84, data.enabled, data.listed)
            self.put("iII", module + 0x88, data.category, data.color, data.detail)
            for offset, label in ((0xB0, data.name), (0xC0, data.alternate), (0x20, f"S{index}".encode())):
                self.cpu.mem_write(module + offset, label + b"\0")

        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_XMM2, bits(case.anchor))
        self.cpu.emu_start(0x8A590, self.exit, count=400000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        result = [(int(text[0][0][1:]) + 1, geometry, text) for geometry, text in self.output]
        return self.reg(UC_X86_REG_XMM0) & 0xFFFFFFFF, self.get("I", self.hud + 0xF8)[0], result


class KeyNameSample(Sample):
    def width(self, *_):
        self.width_calls.append((self.string(self.reg(UC_X86_REG_RDX)), self.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF))
        self.set(UC_X86_REG_XMM0, bits(10))

    def map_key(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 0
        self.keyboard_calls.append(self.reg(UC_X86_REG_RCX))
        self.set(UC_X86_REG_RAX, 0x2B)

    def key_name(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0x2B0000
        assert self.reg(UC_X86_REG_R8) == 50
        self.keyboard_calls.append(50)
        if self.key_result > 0:
            self.cpu.mem_write(self.reg(UC_X86_REG_RDX), b"Key\0")
        self.set(UC_X86_REG_RAX, self.key_result & 0xFFFFFFFF)


def check_key_names(data):
    sample = KeyNameSample(data)
    module, row, hud = sample.modules, sample.measured, sample.hud
    sample.put("Q", module + 8, module + 0xA0)
    sample.put("Q", module + 0xA8, module + 0xB0)
    sample.put("Q", module + 0x18, module + 0xC0)
    sample.cpu.mem_write(module + 0xB0, b"Module\0")
    sample.cpu.mem_write(module + 0xC0, b"module\0")
    sample.put("Q", hud + 0x180, hud + 0x600)
    sample.put("Q", hud + 0x608, hud + 0x620)
    sample.cpu.mem_write(hud + 0x620, b"[%s]\0")
    mouse_slots = {1: 0x190, 2: 0x1A0, 4: 0x1B0, 5: 0x1D0, 6: 0x1C0}
    for vk, offset in mouse_slots.items():
        resource, label = hud + 0x700 + vk * 0x40, hud + 0x900 + vk * 0x40
        sample.put("Q", hud + offset, resource)
        sample.cpu.mem_write(label, f"Mouse{vk}\0".encode())

    flags = tuple(product((False, True), repeat=3))
    total = 0
    for (show, alternate, mouse), vk, key_result in product(flags, (*range(8), 13, 256, 0xFFFFFFFF), (-1, 0, 3)):
        sample.keyboard_calls, sample.width_calls = [], []
        sample.key_result = key_result
        sample.put("B", sample.config + 0x636, show)
        sample.put("B", sample.config + 0x63D, alternate)
        sample.put("I", module + 0x80, vk)
        for key in mouse_slots:
            sample.put("Q", hud + 0x708 + key * 0x40, hud + 0x900 + key * 0x40 if mouse else 0)
        sample.cpu.mem_write(row, bytes(88))
        sample.put("Q", sample.stack, sample.exit)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, hud)
        sample.set(UC_X86_REG_RDX, module)
        sample.set(UC_X86_REG_XMM2, bits(10))
        sample.set(UC_X86_REG_R9, row)
        sample.cpu.emu_start(0x8A930, sample.exit, count=250)

        special = mouse and vk in mouse_slots
        expected_lookup = bool(show and vk and not special)
        if show and vk and (special or key_result > 0):
            label = f"Mouse{vk}".encode() if special else b"Key"
            text = b"[%s]" % (label.lower() if alternate else label.upper())
            assert sample.string(row + 0x10) == text
            assert sample.get("B", row + 0x42) == (1,)
            assert sample.get("f", row + 8) == (22.0,)
            assert sample.width_calls[1:] == [(text, bits(9))]
        else:
            assert sample.get("B", row + 0x42) == (0,)
            assert sample.get("f", row + 8) == (10.0,)
            assert len(sample.width_calls) == 1
        assert sample.width_calls[0] == (b"module" if alternate else b"Module", bits(10))
        assert sample.keyboard_calls == ([vk, 50] if expected_lookup else [])
        assert sample.reg(UC_X86_REG_RIP) == sample.exit
        total += 1
    return total


class LocaleKeyNameSample(KeyNameSample):
    def __init__(self, data, crt):
        super().__init__(data)
        self.crt = crt
        module, hud = self.modules, self.hud
        self.put("Q", module + 8, module + 0xA0)
        self.put("Q", module + 0xA8, module + 0xB0)
        self.put("Q", module + 0x18, module + 0xB0)
        self.cpu.mem_write(module + 0xB0, b"Module\0")
        self.put("I", module + 0x80, 0x41)
        self.put("Q", hud + 0x180, hud + 0x600)
        self.put("Q", hud + 0x608, hud + 0x620)
        self.cpu.mem_write(hud + 0x620, b"%s\0")
        self.put("B", self.config + 0x636, 1)

    def string(self, address):
        return bytes(self.cpu.mem_read(address, 52)).split(b"\0", 1)[0]

    def key_name(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0x2B0000
        assert self.reg(UC_X86_REG_R8) == 50
        self.cpu.mem_write(self.reg(UC_X86_REG_RDX), self.ansi + b"\0")
        self.set(UC_X86_REG_RAX, len(self.ansi.split(b"\0", 1)[0]))

    def convert(self, function):
        byte = c.c_int(self.reg(UC_X86_REG_RCX)).value
        assert -128 <= byte <= 127
        self.set(UC_X86_REG_RAX, function(byte) & 0xffffffff)

    def lower(self, *_):
        self.convert(self.crt.tolower)

    def upper(self, *_):
        self.convert(self.crt.toupper)

    def label_for(self, lowercase, ansi):
        self.ansi = ansi
        self.keyboard_calls, self.width_calls = [], []
        self.put("B", self.config + 0x63D, lowercase)
        self.cpu.mem_write(self.measured, bytes(88))
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.modules)
        self.set(UC_X86_REG_XMM2, bits(10))
        self.set(UC_X86_REG_R9, self.measured)
        self.cpu.emu_start(0x8A930, self.exit, count=1800)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        if self.get("B", self.measured + 0x42) == (0,):
            assert len(self.width_calls) == 1
            return b""
        text = self.string(self.measured + 0x10)
        assert self.width_calls[1:] == [(text, bits(9))]
        return text


def check_key_locales(data, executable):
    assert struct.unpack_from("Q", data, 0x48DC08) == struct.unpack_from("Q", data, 0x10C9630)
    assert struct.unpack_from("Q", data, 0x48DC10) == struct.unpack_from("Q", data, 0x10C9638)
    crt = c.CDLL("msvcrt.dll")
    crt.setlocale.argtypes = (c.c_int, c.c_char_p)
    crt.setlocale.restype = c.c_char_p
    for function in (crt.tolower, crt.toupper):
        function.argtypes = (c.c_int,)
        function.restype = c.c_int
    ctype = 2
    previous = crt.setlocale(ctype, None)
    locales = (b"C", b"English_United States.1252", b"Chinese_China.936")
    witness = b"\xc0Z"
    names = [witness, b"\xe9k", b"\xa0\xb7Ab", b"a\0b", b"\0", b"\xe0a" * 24 + b"Z"]
    names.extend(b"A" + bytes([byte]) + b"z" for byte in range(1, 256))
    cases = list(product((False, True), names))
    payload = "".join(f"{int(lowercase)} {name.hex()}\n" for lowercase, name in cases)
    sample = LocaleKeyNameSample(data, crt)
    try:
        for locale in locales:
            assert crt.setlocale(ctype, locale), locale
            assert sample.label_for(True, witness) == (b"\xe0z" if locale == locales[1] else b"\xc0z")
            result = subprocess.run([executable.resolve(), "--key-case", locale.decode("ascii")], input=payload,
                                    capture_output=True, text=True, check=True)
            for (lowercase, name), line in zip(cases, result.stdout.splitlines(), strict=True):
                expected = sample.label_for(lowercase, name)
                assert bytes.fromhex(line) == expected, (locale, lowercase, name, line, expected)
    finally:
        assert crt.setlocale(ctype, previous)
    return len(locales) * len(cases)


def check_suffix_values(data):
    sample = Sample(data)
    for page in (0x4F000, 0x52000, 0x55000, 0x5E000, 0x67000, 0x7E000, 0x9C000, 0x9F000, 0xA8000,
                 0xB5000, 0xBD000, 0xBF000, 0xC2000, 0xCC000, 0xCD000, 0xCE000, 0x469000, 0x46D000):
        sample.cpu.mem_map(page, 0x1000)
        sample.cpu.mem_write(page, data[page:page + 0x1000])
    module = sample.modules
    resource = sample.hud + 0x600
    format_entry = sample.exit + 0x100
    copy_entry = sample.exit + 0x110
    members = (0x98, 0xA8, 0xB8, 0xC8, 0xD8, 0xE8, 0x198, 0x1A8, 0x1B8, 0xA98, 0xAA8, 0xAB8, 0xAC8,
               0xAD8, 0xAE8, 0xB38, 0xB48, 0xB58, 0x8BA0, 0x102A0, 0x102B0, 0x102C0, 0x102E8)
    for index, member in enumerate(members):
        wrapper = resource + index * 16
        sample.put("Q", module + member, wrapper)
        sample.put("Q", wrapper + 8, member)
    # The callbacks pass resource tokens to CRT substitutes. No recovered text is assumed.
    sample.put("Q", 0x49E588, format_entry)
    sample.put("Q", 0x48DBC8, copy_entry)
    sample.put("Q", 0x465210, 0x49E208)
    sample.cpu.mem_write(format_entry, b"\xc3")
    sample.cpu.mem_write(copy_entry, b"\xc3")
    args = []

    def capture_format(*_):
        assert sample.reg(UC_X86_REG_RCX) == module + 0x20
        assert sample.reg(UC_X86_REG_RDX) == 64
        varargs = sample.reg(UC_X86_REG_R9)
        values = tuple(sample.get(fmt, varargs + index * 8)[0] for index, fmt in enumerate(argument_format))
        args.append(("format", sample.reg(UC_X86_REG_R8), values))

    def capture_copy(*_):
        assert sample.reg(UC_X86_REG_RCX) == module + 0x20
        assert sample.reg(UC_X86_REG_RDX) == 64
        args.append(("copy", sample.reg(UC_X86_REG_R8), ()))

    sample.cpu.hook_add(UC_HOOK_CODE, capture_format, begin=format_entry, end=format_entry)
    sample.cpu.hook_add(UC_HOOK_CODE, capture_copy, begin=copy_entry, end=copy_entry)
    total = 0

    def check(address, member, fmt="", *expected, operation="format"):
        nonlocal argument_format, total
        argument_format = fmt
        args.clear()
        sample.put("Q", sample.stack, sample.exit)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, module)
        sample.cpu.emu_start(address, sample.exit, count=120)
        assert sample.reg(UC_X86_REG_RIP) == sample.exit
        assert sample.reg(UC_X86_REG_RAX) & 0xFF == 1
        want = [] if member is None else [(operation, member, expected)]
        assert args == want, (hex(address), args, want)
        total += 1

    argument_format = ""
    durations = (-(1 << 31), -1, 0, 25, (1 << 31) - 1)
    for address, offset in ((0x5EC70, 0x6C), (0x9CEB0, 0x1F0)):
        for duration in durations:
            sample.put("i", sample.config + offset, duration)
            check(address, 0x98, "i", duration)

    for rate, truncated in ((-3.75, -3), (0.75, 0), (12.75, 12), (2**31, -(2**31)), (math.nan, -(2**31))):
        sample.put("f", sample.config + 0x5C, rate)
        check(0x55BE0, 0x102E8, "i", truncated)
    for rate in (-0.5, 0, 8.75):
        sample.put("f", sample.config + 0x310, rate)
        check(0xBDEE0, 0x8BA0, "d", rate)
    for first, second in ((-1.25, 2.75), (2.75, -1.25), (1.5, 1.5)):
        sample.put("2f", sample.config + 0x234, first, second)
        check(0x9FEB0, 0xA98, "dd", first, second)
    for mode in (-1, 0, 1):
        sample.put("i", sample.config + 0x3B8, mode)
        if mode:
            check(0xCE500, 0xAA8, operation="copy")
        else:
            sample.put("2f", sample.config + 0x3C4, 85.0, 65.5)
            check(0xCE500, 0xA98, "dd", 85.0, 65.5)
    sample.put("fB3xf", sample.config + 0x2DC, 3.5, 0, 0.25)
    for history, expansion in product((-1, 0, 4), (0, 1, 0xFF)):
        sample.put("i", sample.config + 0x2E8, history)
        sample.put("B", sample.config + 0x2E0, expansion)
        if history > 0:
            check(0xB5A00, 0xA8, "di", 3.5, history)
        elif expansion:
            check(0xB5A00, 0xB8, "dd", 3.5, 0.25)
        else:
            check(0xB5A00, 0x98, "d", 3.5)

    for mode in (-1, 0, 1, 2, 3, 4, 5):
        sample.put("i", sample.config + 0x608, mode)
        check(0xBF2C0, (0xAB8, 0xAC8, 0xAD8, 0xAE8)[mode] if 0 <= mode < 4 else None)
        sample.put("i", sample.config + 0x36C, mode)
        check(0xCCFB0, 0x102A0, "Q", 0x102C0 if mode else 0x102B0)
        sample.put("i", sample.config + 0x1C, mode)
        check(0x4F990, 0xB38, "Q", 0xB48 if mode == 1 else 0xB58)
        sample.put("i", sample.config + 0x1C4, mode)
        check(0x7E690, 0x98, "Q", (0xC8, 0xE8, 0xD8, 0xB8, 0xA8)[mode] if 0 <= mode < 5 else 0xE8)
        sample.put("i", sample.config + 0x274, mode)
        check(0xA8780, 0x198, "Q", 0x1A8 if 0 <= mode < 2 else 0x1B8)
    for version, mode in product((15, 36, 37, 54), (0, 1, 2)):
        sample.put("i", 0x49E208, version)
        sample.put("i", sample.config + 0x88, mode)
        check(0x67520, 0xB8, "Q", 0xD8 if version < 37 and mode == 1 else 0xC8)

    # Timer's state overlaps other modules' resource members in this synthetic object.
    sample.put("f", sample.config + 0x3A8, 2.25)
    for interval, (alternation, gated, paused) in product((-1, 0, 3), product((False, True), repeat=3)):
        sample.put("i", sample.config + 0x3AC, interval)
        sample.put("2B", module + 0xB4, alternation, gated)
        sample.put("B", module + 0xBC, paused)
        check(0xC2A10, 0x98, "d", 1.0 if gated or (interval > 0 and not alternation) else 2.25)
    return total


def check_misplace_configuration(data):
    sample = Sample(data)
    for page in (0x9F000, 0xA0000):
        sample.cpu.mem_map(page, 0x1000)
        sample.cpu.mem_write(page, data[page:page + 0x1000])
    # The image's actual version selector remains in the mapped data page.
    sample.put("Q", 0x465210, 0x49E208)
    assert sample.get("i", 0x49E208)[0] in (15, 54)

    def run(address, module):
        sample.put("Q", sample.stack, sample.exit)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, module)
        sample.set(UC_X86_REG_RDX, 0)
        sample.cpu.emu_start(address, sample.exit, count=100)
        assert sample.reg(UC_X86_REG_RIP) == sample.exit

    # Both captured versions return before reading the module or frame reference.
    run(0x9FF10, 0)
    for enabled, vk in ((0, 0), (1, 65), (0, 255), (0xFF, 256)):
        sample.put("B3xI", sample.config + 0x228, enabled, vk)
        run(0xA0CF0, sample.modules)
        assert sample.get("IB", sample.modules + 0x80) == (vk, enabled)
    return 5


def check_transitions(data):
    sample = Sample(data)
    module = sample.modules
    cleanup_entry = sample.exit + 0x100
    cleanup_stamps = []
    sample.put("Q", module, sample.module_vtable)
    sample.put("Q", sample.module_vtable + 0x30, cleanup_entry)
    sample.cpu.mem_write(cleanup_entry, b"\xc3")

    def cleanup(*_):
        assert sample.reg(UC_X86_REG_RCX) == module
        assert sample.reg(UC_X86_REG_RDX) == sample.context
        cleanup_stamps.append(sample.get("Q", module + 0x78)[0])

    sample.cpu.hook_add(UC_HOOK_CODE, cleanup, begin=cleanup_entry, end=cleanup_entry)
    mask = (1 << 64) - 1
    times = [(1000, 1000 - age) for age in (0, 1, 60, 100, 125, 190, 249, 250, 251, 800)]
    times.extend(((0, mask), (10, mask - 49), (500, 501)))
    for now, previous in times:
        elapsed = (now - previous) & mask
        expected = (now - max(250 - elapsed, 0)) & mask
        for enabled in (False, True):
            cleanup_stamps.clear()
            sample.put("Q", sample.stack, sample.exit)
            sample.put("Q", sample.context + 0x50, now)
            sample.put("Q", module + 0x78, previous)
            sample.set(UC_X86_REG_RSP, sample.stack)
            sample.set(UC_X86_REG_RCX, module)
            sample.set(UC_X86_REG_RDX, sample.context)
            sample.set(UC_X86_REG_R8, enabled)
            sample.cpu.emu_start(0x3E380, sample.exit, count=40)
            assert sample.reg(UC_X86_REG_RIP) == sample.exit
            assert sample.get("Q", module + 0x78) == (expected,), (now, previous, enabled)
            assert cleanup_stamps == ([] if enabled else [previous]), (now, previous, enabled)
    return len(times) * 2


def check_phase4_width(data):
    sample = Sample(data)
    window = sample.context + 0x200
    window_ref = sample.context + 0x400
    host = sample.context + 0x500
    host_vtable = sample.context + 0x600
    host_window = sample.context + 0x700
    stage = sample.context + 0x800
    width_entry = sample.exit + 0x110

    sample.put("Q", sample.context + 8, window_ref)
    sample.put("Q", window_ref, window)
    sample.put("2Q", window, host, host_window)
    sample.put("Q", host, host_vtable)
    sample.put("Q", host_vtable + 0x58, width_entry)
    sample.put("I", stage, 4)
    sample.put("B", sample.config + 0x630, 1)
    sample.put("2Q", sample.rows, 0, 0)

    pixel_width = 240
    width_queries = []

    def host_width(*_):
        assert sample.reg(UC_X86_REG_RDX) == host_window
        width_queries.append(pixel_width)
        sample.set(UC_X86_REG_RAX, pixel_width)

    sample.cpu.mem_write(width_entry, b"\xc3")
    sample.cpu.hook_add(UC_HOOK_CODE, host_width, begin=width_entry, end=width_entry)

    def reset_sizes():
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, window)
        # Stop after the original reset writes the size sentinels.
        sample.cpu.emu_start(0x4A30, 0x4BF8, count=200)
        assert sample.reg(UC_X86_REG_RIP) == 0x4BF8
        assert sample.get("2i", window + 0xD4) == (-1, -1)
        assert sample.get("4Q", window + 0xF0) == (0x7FEFFFFFFFFFFFFF,) * 4

    def phase4(now, scale, corners):
        sample.put("Q", sample.context + 0x50, now)
        sample.put("f", sample.config + 0x640, scale)
        sample.put("B", sample.config + 0x63B, corners)
        sample.put("2Q", sample.hud + 0xE0, sample.rows, sample.rows + 0x10)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, sample.hud)
        sample.set(UC_X86_REG_RDX, sample.context)
        sample.set(UC_X86_REG_R8, stage)
        sample.cpu.emu_start(0x8C150, 0x8A590, count=200)
        assert sample.reg(UC_X86_REG_RIP) == 0x8A590
        assert sample.get("Q", sample.hud + 0xE8) == (sample.rows,)
        return struct.unpack("<f", struct.pack("<I", sample.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF))[0]

    reset_sizes()
    anchors = [phase4(100, 0.5, 0)]
    pixel_width = 360
    anchors.append(phase4(102, 1.0, 1))
    reset_sizes()
    anchors.append(phase4(104, 1.0, 1))
    assert anchors == [239.0, 238.0, 178.0], anchors
    assert width_queries == [240, 360], width_queries
    assert sample.get("d", window + 0xF8) == (180.0,)
    return anchors, width_queries


def cases():
    yield Case([])
    yield Case([(30, 1, 500, 1, 1), (100, 1, 0, 1, 1), (20, 1, 500, 1, 1)])
    for mask in range(16):
        yield Case([(10 + index, bool(index % 2), 249 + bool(index % 4), index % 6, index % 8 != 0)
                    for index in range(44)], mask, 1, True, True)
    for elapsed in range(251):
        yield Case([(20, 1, elapsed, 0, 1), (30, 0, elapsed, 0, 1)],
                   corners=elapsed % 2, extras=elapsed % 2 == 0)
    for alternate in (False, True):
        yield Case([(index * 2.25, 1, 500, 0, 1) for index in range(9)],
                   extras=True, alternate=alternate, missing_extras=True)
    for suffix, keys, alternate in product((False, True), repeat=3):
        yield Case([(10 + index, 1, 500, index, 1) for index in range(4)],
                   extras=suffix, alternate=alternate, keys=keys)
    rng = random.Random(113)
    for count in (1, 2, 3, 4, 5, 6, 15, 23, 24, 25, 31, 38, 44, 64, 128, 129):
        for variation in range(10):
            values = ([11.5] * count if variation == 0 else
                      list(range(count)) if variation == 1 else
                      list(reversed(range(count))) if variation == 2 else
                      [rng.choice([8.5, 8.5, 11.75, 20.0, rounded(rng.uniform(-8, 100))]) for _ in range(count)])
            yield Case([(width, 1, rng.choice([0, 1, 100, 125, 200, 249, 500]), 3, 1)
                        for width in values], corners=variation % 2, extras=variation % 3 != 0,
                       alternate=variation % 3 == 1, scale=1.3 if variation % 2 else 1,
                       line=9.7 if variation % 3 else 10.25)


def check_heap_sort(sample, client):
    fallback = []

    def enter_heap(*_):
        assert sample.get("Q", sample.reg(UC_X86_REG_RSP) + 0x40) == (0,)
        first = sample.reg(UC_X86_REG_R13)
        count = sample.reg(UC_X86_REG_RDI)
        widths = {sample.get("f", first + index * 88 + 8)[0] for index in range(count)}
        fallback.append((count, len(widths) < count))

    hook = sample.cpu.hook_add(UC_HOOK_CODE, enter_heap, begin=0x8E8CF, end=0x8E8CF)
    combinations = ((44, 24, False, False), (44, 24, True, True),
                    (64, 40, False, True), (64, 40, True, False))
    try:
        for count, heap_count, corners, tied in combinations:
            # Interleave the odd ranks in each half, then append the even ranks.
            # The resulting narrow partitions exhaust the sort depth.
            ranks = [rank for odd in range(1, count // 2 + 1, 2) for rank in (odd, odd + count // 2)]
            ranks.extend(range(2, count + 1, 2))
            if tied:
                ranks[ranks.index(count - 3)] = count - 4
            entries = [(count - rank + 20.0, index % 4 != 2, (index * 37) % 250, 1, 1)
                       for index, rank in enumerate(ranks)]
            inputs = Case(entries, corners=corners, extras=True)
            fallback.clear()
            want, got = sample.run(inputs), client.run(inputs)
            assert fallback == [(heap_count, tied)], (count, corners, fallback)
            assert want == got, (count, corners, tied, want[:2], got[:2])
    finally:
        sample.cpu.hook_del(hook)
    return len(combinations)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    parser.add_argument("--keys-trace", type=Path)
    args = parser.parse_args()
    cpp = Client(args.dll)
    for path in args.images:
        data = path.read_bytes()
        sample = Sample(data)
        completed = rows = 0
        for index, inputs in enumerate(cases()):
            want, got = sample.run(inputs), cpp.run(inputs)
            if want != got:
                difference = next(((a, b) for a, b in zip(want[2], got[2]) if a != b), None)
                raise AssertionError((index, len(inputs.entries), want[:2], got[:2], difference))
            completed += 1
            rows += len(got[2])
        print(f"{path}: {completed} matching list frames, {rows} rows")
        print(f"{path}: {check_heap_sort(sample, cpp)} matching heap fallback frames")
        anchors, width_queries = check_phase4_width(data)
        print(f"{path}: phase 4 anchors {anchors}, {len(width_queries)} host width reads {width_queries}")
        print(f"{path}: {check_transitions(data)} matching module transition cases")
        print(f"{path}: {check_key_names(data)} matching module key name cases")
        if args.keys_trace:
            print(f"{path}: {check_key_locales(data, args.keys_trace)} matching signed ANSI key names")
        print(f"{path}: {check_suffix_values(data)} matching module suffix cases")
        print(f"{path}: {check_misplace_configuration(data)} matching Misplace gate and refresh cases")


if __name__ == "__main__":
    main()
