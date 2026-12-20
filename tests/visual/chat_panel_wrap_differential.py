"""Replay panel body wrapping in the two original memory images."""

import argparse
import ctypes
import sys
from dataclasses import dataclass
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R12, UC_X86_REG_R13, UC_X86_REG_R14,
    UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSP, UC_X86_REG_XMM2, UC_X86_REG_XMM7, UC_X86_REG_XMM9, UC_X86_REG_XMM10, UC_X86_REG_XMM11,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Sample as FontSample
from tests.visual.notifications_queue_differential import QueueSample
from tools.image_index import Image


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def value(word):
    return struct.unpack("<f", struct.pack("<I", word & 0xffffffff))[0]


def width(text):
    result = 0.0
    for byte in text:
        if byte & 0xc0 != 0x80:
            advance = {32: f32(0.1), ord("W"): 3.25, ord("i"): 0.75}.get(byte, 2.5)
            result = f32(result + advance)
    return result


@dataclass(frozen=True)
class Case:
    body: bytes
    inner_width: float = 16.0
    title: float = 0.0
    signed_padding: float = 0.0
    size: float = 8.5

    @property
    def limits(self):
        first = f32(f32(f32(self.inner_width) - f32(self.title)) + f32(f32(self.signed_padding) * 2))
        return first, f32(first + f32(self.title))

    def trace_input(self):
        first, continuation = self.limits
        return f"{first:.9g} {continuation:.9g} {f32(self.size):.9g} {self.body.hex() or '-'}\n"


class WrapSample(QueueSample):
    space_entry = QueueSample.exit + 0x100
    wrap_end = 0x957e2

    def __init__(self, image, font=None, classify_space=None):
        super().__init__(image)
        self.original_font = font
        self.classify_space = classify_space
        self.put("Q", 0x48db58, self.space_entry)
        self.stub(self.space_entry, self.is_space)
        self.stub(0x464350, self.duplicate)
        self.stub(0x4643a0, self.allocate)
        self.stub(0x4643c0, self.copy)
        self.stub(0x4643d0, self.copy)
        self.stub(0x4643f0, self.append)
        self.stub(0x464420, self.length)
        self.cpu.hook_add(UC_HOOK_CODE, self.split_length, begin=0x9547c, end=0x9547c)

    def is_space(self, *_):
        byte = ctypes.c_int32(self.reg(UC_X86_REG_RCX)).value
        assert -128 <= byte <= 127 and byte != 0
        result = self.classify_space(byte) if self.classify_space else bytes([byte & 255]).isspace()
        self.set(UC_X86_REG_RAX, int(result))

    def copy(self, *_):
        destination, source, size = (self.reg(r) for r in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        self.cpu.mem_write(destination, bytes(self.cpu.mem_read(source, size)))
        self.set(UC_X86_REG_RAX, destination)

    def append(self, *_):
        destination, source = (self.reg(r) for r in (UC_X86_REG_RCX, UC_X86_REG_RDX))
        self.cpu.mem_write(destination + len(self.string(destination)), self.string(source) + b"\0")
        self.set(UC_X86_REG_RAX, destination)

    def length(self, *_):
        self.set(UC_X86_REG_RAX, len(self.string(self.reg(UC_X86_REG_RCX))))

    def string(self, address):
        data = bytes(self.cpu.mem_read(address, 1024))
        return data[:data.index(0)]

    def split_length(self, *_):
        self.split_lengths.append(self.reg(UC_X86_REG_RDX))

    def label_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        token = self.string(self.reg(UC_X86_REG_RDX))
        size = value(self.reg(UC_X86_REG_XMM2))
        length = self.reg(UC_X86_REG_R9) & 0xffffffff
        if self.original_font:
            font = self.original_font
            font.cpu.mem_write(font.text, token + b"\0")
            result = value(font.call(0xebd0, font.type0, font.text, r9=length, size=size))
        elif length == 0x7fffffff:
            assert size == self.font_size
            result = width(token)
        else:
            self.probes.append((token, size, length))
            prefix = token[:length]
            if len(prefix) > 256:  # The native 257-byte strncpy_s buffer includes the NUL.
                prefix = b""
            result = f32(width(prefix) * f32(size / self.font_size))
        self.float_result(result)

    def wrap(self, case, *, budget=100000):
        self.font_size = f32(case.size)
        self.probes = []
        self.split_lengths = []
        self.next_alloc = self.heap
        self.cpu.mem_write(self.strings, case.body + b"\0")
        self.put("Q", self.objects + 0x10, self.strings)
        sp = self.stack + 8
        self.cpu.mem_write(sp, bytes(0x200))
        self.put("i", sp + 0x54, int(self.font_size))
        self.put("Q", sp + 0x60, self.list)
        self.put("Q", sp + 0xa0, self.list + 0x100)
        self.put("f", sp + 0xf0, case.signed_padding)
        for register, argument in (
            (UC_X86_REG_RSP, sp), (UC_X86_REG_R12, self.objects), (UC_X86_REG_R14, self.space_entry),
            (UC_X86_REG_RBX, self.list), (UC_X86_REG_XMM7, bits(self.font_size)),
            (UC_X86_REG_XMM9, bits(case.inner_width)), (UC_X86_REG_XMM10, bits(case.signed_padding)),
            (UC_X86_REG_XMM11, bits(case.title)),
        ):
            self.set(register, argument)
        self.cpu.emu_start(0x9503e, self.wrap_end, count=budget)
        if self.reg(UC_X86_REG_RIP) != self.wrap_end:
            return None
        first = self.reg(UC_X86_REG_R13)
        (end,) = self.get("Q", sp + 0x58)
        assert first <= end and (end - first) % 16 == 0
        return [(self.string(address), measured_bits)
                for offset in range(first, end, 16)
                for address, measured_bits in (self.get("QI", offset),)]


def comparable_cases():
    yield Case(b"")
    yield Case(b"\0ignored")
    yield Case(b"ab\0ignored")
    yield Case(b"ab \t\0ignored")
    yield Case(b" \t\r\n\f\v ")
    yield Case(b"  \tone\r\ntwo\tthree\vfour  ", 21.25, 4.5, -1.25)
    yield Case(b"a b c", 5)
    yield Case(b"a b c", 6, 1)
    yield Case(b"a b c", 6, 1.01)
    yield Case("安 é 😀 文字".encode(), 11.5, 1)
    yield Case(b"W ii W ii W ii", 25.125, 7.355, -1.537)
    rng = random.Random(4052)
    words = [b"a", b"ii", b"Wi", b"iW", b"e", b"...", b"WORD", "é".encode(), "安".encode()]
    gaps = [b" ", b"  ", b"\r\n", b"\t\v ", b"\f"]
    for _ in range(200):
        text = b"".join(rng.choice(words) + rng.choice(gaps) for _ in range(rng.randint(1, 15)))
        yield Case(text, rng.uniform(26, 50), rng.uniform(0, 8), rng.uniform(-2, 0))


def rows(*texts):
    return [(text, bits(width(text))) for text in texts]


def trace(x64, cases, *, use_hud_font=False, locale=None):
    data = "".join(case.trace_input() for case in cases)
    command = [x64.resolve()]
    if use_hud_font:
        command.append("--hud-font")
    if locale is not None:
        command.extend(("--msvcrt-locale", locale.decode("ascii")))
    output = subprocess.run(command, input=data, capture_output=True, text=True, check=True).stdout
    snapshots = []
    for frame in output.splitlines():
        count, *parts = frame.split()
        assert len(parts) == int(count) * 2, frame
        snapshots.append([(b"" if token == "-" else bytes.fromhex(token), int(measured_bits))
                          for measured_bits, token in zip(parts[::2], parts[1::2])])
    assert len(snapshots) == len(cases), (len(snapshots), len(cases))
    return snapshots


def split_cases():
    yield Case("éiiii".encode(), 20, 19.2)
    yield Case(b"WWWW W", 8, 1)
    yield Case(b"ii WWWW W", 8, 4)
    yield Case("😀安😀é".encode(), 5.1)
    yield Case(b"W" * 270, 600, size=256.0)
    yield Case(b"W" * 270, 600, size=257.0)
    yield Case(b"W" * 40, 40, size=0.75)
    rng = random.Random(95456)
    for _ in range(64):
        word = "".join(rng.choices("WiAé安😀", k=rng.randint(8, 18))).encode()
        start = rng.uniform(4.0, 11.0)
        title = rng.uniform(0.0, 6.0)
        yield Case(b"ii " + word + b" iid tail", start + title, title, size=rng.uniform(4.0, 32.0))


def hud_font_cases():
    for size, width, title in ((8, 110, 32.5), (12.5, 190, 62.5), (16, 240, 90), (21, 290, 95)):
        for word in (b"W" * 75, b"&a" + b"AV" * 50, b"\\&e" * 32, ("aé安😀" * 23).encode()):
            yield Case(b"iWi " + word + b" &cEnd &rnow", width, title, -2, size)


class WrapFontSample(FontSample):
    def length(self):
        address, = self.registers(UC_X86_REG_RCX)
        data = bytes(self.cpu.mem_read(address, 1024 if address == self.text else 257))
        self.result(UC_X86_REG_RAX, data.index(0))


def captured_hud_font(image):
    font = WrapFontSample(image)
    font.put("3B", font.type0 + 0x1299c, 0, 0, 1)  # Chat formatting and escapes.
    copy_stub = font.memory + 0x60
    assert image.unpack("Q", 0x48dbe8) == image.unpack("Q", 0x10c9610)
    font.put("Q", font.base + 0x48dbe8, copy_stub)

    def bounded_copy():
        dest, capacity, source, count = font.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        assert capacity == 257 and source == font.text
        data = bytes(font.cpu.mem_read(source, 1024))
        prefix = data[:min(count, data.index(0))]
        result = 0 if len(prefix) < capacity else 34
        font.cpu.mem_write(dest, b"\0" if result else prefix + b"\0")
        font.result(UC_X86_REG_RAX, result)

    font.stub(copy_stub, bounded_copy)
    return font


def check_space_locales(image, executable):
    if sys.platform != "win32":
        return 0
    crt = ctypes.CDLL("msvcrt.dll")
    crt.setlocale.argtypes = [ctypes.c_int, ctypes.c_char_p]
    crt.setlocale.restype = ctypes.c_char_p
    crt.isspace.argtypes = [ctypes.c_int]
    crt.isspace.restype = ctypes.c_int
    ctype = 2  # LC_CTYPE for the Windows CRT.
    previous = crt.setlocale(ctype, None)
    cases = [Case(b"a\xa0b"), Case(b"\t\xa0a\xa0\xa0b\xa0\n"), Case("A\u00a0B".encode()),
             Case(b"abc\xa0xyz", 10), Case(b"\xa0\xa0")]
    cases.extend(Case(b"a" + bytes([byte]) + b"b") for byte in range(1, 256))
    locales = (b"C", b"English_United States.1252", b"Chinese_China.936")
    sample = WrapSample(image.data, classify_space=crt.isspace)
    try:
        for locale in locales:
            assert crt.setlocale(ctype, locale), locale
            expected = [sample.wrap(case) for case in cases]
            witness = b"a b" if locale == locales[1] else b"a\xa0b"
            assert expected[0][0][0] == witness, (locale, expected[0])
            actual = trace(executable, cases, locale=locale)
            assert actual == expected, (locale, actual, expected)
    finally:
        assert crt.setlocale(ctype, previous)
    return len(cases) * len(locales)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs="+", type=Path)
    args = parser.parse_args()
    common = list(comparable_cases())
    splits = list(split_cases())
    stalled = [Case(b"W", 8, 7), Case(b"a b", 5, 8), Case("é😀".encode(), 0.1)]
    expected = [rows(b"", b"W"), rows(b"", b"a b"), rows("é".encode(), "😀".encode())]
    observed = trace(args.executable, common + splits + stalled)
    assert observed[len(common) + len(splits):] == expected, observed[len(common) + len(splits):]
    actual_font_cases = list(hud_font_cases())
    actual_font_rows = trace(args.executable, actual_font_cases, use_hud_font=True)

    for image in args.images:
        captured = Image(image)
        assert captured.unpack("Q", 0x48db58) == captured.unpack("Q", 0x10c9580)
        sample = WrapSample(captured.data)
        for case, actual in zip(common, observed):
            original = sample.wrap(case)
            assert not sample.probes, (case, sample.probes)
            assert actual == original, (case, actual, original)

        for case, actual in zip(splits, observed[len(common):]):
            original = sample.wrap(case)
            assert sample.probes, case
            assert actual == original, (case, actual, original)

        split_bytes, oversized = splits[:2]
        assert sample.wrap(split_bytes)[0] == (b"\xc3", bits(2.5))
        assert sample.probes[:2] == [(split_bytes.body, 1.0, 8), (split_bytes.body, 2.0, 8)]
        assert sample.wrap(oversized)[0] == (b"WWW", bits(9.75))
        for case in stalled:
            assert sample.wrap(case, budget=1000) is None and sample.split_lengths[-2:] == [0, 0], case
        print(f"{image.parent.name}: {len(common)} ordinary and {len(splits)} overlong wraps matched")

        font_sample = WrapSample(captured.data, captured_hud_font(captured))
        for case, actual in zip(actual_font_cases, actual_font_rows):
            original = font_sample.wrap(case)
            assert actual == original, (case, actual, original)
            assert font_sample.split_lengths and all(font_sample.split_lengths), case
        print(f"{image.parent.name}: {len(actual_font_cases)} wraps matched with captured HUD font metrics")
        locale_cases = check_space_locales(captured, args.executable)
        if locale_cases:
            print(f"{image.parent.name}: {locale_cases} wraps matched with the Windows msvcrt classifier")
    print(f"{len(stalled)} originally stalling cases consumed their complete input")


if __name__ == "__main__":
    main()
