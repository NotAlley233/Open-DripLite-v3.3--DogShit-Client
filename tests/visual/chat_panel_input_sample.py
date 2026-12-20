"""Replay byte-oriented chat entry and clipboard input on the two original images."""

import argparse
import ctypes
from errno import ERANGE
from pathlib import Path
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.chat_unread_differential import BadgeSample, Frame, Viewport
from tests.visual.notifications_differential import Sample


class InputSample(Sample):
    draft = Sample.hud + 0x11c
    cursor = Sample.hud + 0x1a0
    clipboard = Sample.strings
    clipboard_handle = Sample.objects + 0x800
    move_resolver = 0x42ddc0
    move_fallback = 0x42dec0
    key_slot, character_slot, copy_slot, paste_slot = 0x988d0, 0x99160, 0x98f10, 0x99040

    def __init__(self, data, ctype=None):
        super().__init__(data)
        self.ctype = ctype
        if ctype:
            assert self.get("2Q", 0x48db50) == self.get("2Q", 0x10c9578)
        self.move_export = 0
        capture_base, = self.get("Q", 0x465210)
        capture_base -= 0x49e208
        panel_vtable = self.list + 0x100
        self.put("Q", self.hud, panel_vtable)
        for offset, expected in ((0x10, 0x49070), (0x70, self.key_slot),
                                 (0x78, self.character_slot), (0x80, self.copy_slot), (0x88, self.paste_slot)):
            captured, = self.get("Q", 0x46b7d8 + offset)
            assert captured - capture_base == expected
            self.put("Q", panel_vtable + offset, expected)
        for slot, expected in ((0x49e570, self.move_resolver), (0x48cd48, 0x42c790)):
            assert self.get("Q", slot) == (capture_base + expected,)
            self.put("Q", slot, expected)
        self.put("B", self.hud + 0x84, 1)
        self.put("Q", 0x466230, self.context + 0x500)
        self.put("Q", 0x49ec48, 0)
        self.put("B", 0x4a4ea8, 0)
        self.put("128i", 0x49e230, *([-1] * 128))
        self.put("Q", self.list, self.hud)

        for address, callback in (
            (0x3da90, self.panel_list), (0x4226e0, lambda *_: None),
            (0x464420, self.string_length), (0x4643e0, self.fill),
            (0x4643c0, self.copy), (0x4643d0, self.move),
            (0x464620, lambda *_: self.result(self.objects)),
        ):
            self.stub(address, callback)
        for index, (slot, callback) in enumerate((
            (0x48db50, self.isalnum), (0x48db58, self.isspace),
            (0x48d7e8, self.crt_module), (0x48d7f0, self.crt_proc),
            (0x48d9e8, self.key_state), (0x48d990, lambda *_: self.result(0)),
            (0x48da30, self.open_clipboard), (0x48d9c8, self.clipboard_data),
            (0x48d828, self.lock_clipboard), (0x48d830, self.unlock_clipboard),
            (0x48da10, self.invalidate), (0x48d998, self.close_clipboard),
        )):
            address = self.exit + 0x100 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.cpu.hook_add(UC_HOOK_CODE, self.secure_move, begin=self.move_fallback,
                          end=self.move_fallback)
        self.cpu.hook_add(UC_HOOK_CODE, self.secure_result, begin=0x42df28, end=0x42df28)

    def result(self, value):
        self.set(UC_X86_REG_RAX, value)

    def arguments(self, count):
        registers = (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        return tuple(self.reg(register) for register in registers[:count])

    def c_string(self, address, capacity):
        raw = bytes(self.cpu.mem_read(address, capacity))
        return raw[:raw.index(0)]

    def panel_list(self, *_):
        self.put("3Q", self.reg(UC_X86_REG_RCX), self.list, self.list + 8, self.list + 8)

    def string_length(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        self.result(len(self.c_string(address, 128 if address == self.draft else 1026)))

    def isalnum(self, *_):
        byte = self.reg(UC_X86_REG_RCX)
        assert 0 <= byte <= 255
        self.classified.append(byte)
        self.result(int(self.ctype.isalnum(byte) if self.ctype else bytes([byte]).isalnum()))

    def isspace(self, *_):
        byte = self.reg(UC_X86_REG_RCX)
        assert 0 <= byte <= 255
        self.result(int(self.ctype.isspace(byte) if self.ctype else bytes([byte]).isspace()))

    def crt_module(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        assert self.get("22s", address) == ("msvcrt.dll\0".encode("utf-16le"),)
        self.result(self.objects + 8)

    def crt_proc(self, *_):
        module, name = self.arguments(2)
        assert module == self.objects + 8
        assert self.c_string(name, 16) == b"memmove_s"
        self.result(self.move_export)

    def secure_move(self, *_):
        destination, capacity, source, count = self.arguments(4)
        self.secure_moves.append((destination - self.draft, capacity, source - self.draft, count))

    def secure_result(self, *_):
        self.secure_results.append(self.reg(UC_X86_REG_RAX))

    def transfer(self, name):
        destination, source, count = self.arguments(3)
        self.transfers.append((name, destination, source, count))
        if count:
            self.cpu.mem_write(destination, bytes(self.cpu.mem_read(source, count)))
        self.result(destination)

    def copy(self, *_):
        self.transfer("copy")

    def move(self, *_):
        self.transfer("move")

    def fill(self, *_):
        destination, byte, count = self.arguments(3)
        self.cpu.mem_write(destination, bytes([byte]) * count)
        self.result(destination)

    def key_state(self, *_):
        key, = self.arguments(1)
        self.result(0x8000 if key in self.pressed else 0)

    def open_clipboard(self, *_):
        assert self.arguments(1) == (self.window,)
        self.clipboard_calls.append("open")
        self.result(1)

    def clipboard_data(self, *_):
        assert self.arguments(1) == (1,)  # CF_TEXT
        self.clipboard_calls.append("CF_TEXT")
        self.result(self.clipboard_handle if self.clipboard_available else 0)

    def lock_clipboard(self, *_):
        assert self.arguments(1) == (self.clipboard_handle,)
        self.clipboard_calls.append("lock")
        self.result(self.clipboard)

    def unlock_clipboard(self, *_):
        assert self.arguments(1) == (self.clipboard_handle,)
        self.clipboard_calls.append("unlock")
        self.result(0)

    def invalidate(self, *_):
        assert self.arguments(3) == (self.window, 0, 1)
        self.clipboard_calls.append("invalidate")
        self.result(1)

    def close_clipboard(self, *_):
        self.clipboard_calls.append("close")
        self.result(1)

    def call(self, address, rcx, rdx=0, r8=0, r9=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, rcx)
        self.set(UC_X86_REG_RDX, rdx)
        self.set(UC_X86_REG_R8, r8)
        self.set(UC_X86_REG_R9, r9)
        self.cpu.emu_start(address, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.reg(UC_X86_REG_RSP) == self.stack + 8
        return self.reg(UC_X86_REG_RAX)

    def reset(self, text, cursor, anchor, opened=True):
        assert 0 <= cursor <= len(text) < 128 and 0 <= anchor <= len(text)
        self.cpu.mem_write(self.draft, text + bytes(128 - len(text)))
        self.put("2Q", self.cursor, cursor, anchor)
        self.put("B", self.hud + 0x110, opened)
        self.put("I", self.objects, 0)
        self.classified = []
        self.transfers = []
        self.secure_moves = []
        self.secure_results = []
        self.clipboard_calls = []
        self.pressed = set()

    def snapshot(self):
        return (self.c_string(self.draft, 128), *self.get("2Q", self.cursor))

    def character(self, value):
        return self.call(self.character_slot, self.hud, value) & 255

    def message(self, message, key):
        return self.call(0xe82c0, self.window, message, key)

    def paste(self, text, available=True):
        self.cpu.mem_write(self.clipboard, text + bytes(1026 - len(text)))
        self.clipboard_available = available
        self.pressed = {0x11}
        self.message(0x100, 0x56)  # WM_KEYDOWN, VK_V

    def word(self, text_size, right):
        size_pointer = self.objects + 0x10
        self.put("Q", size_pointer, text_size)
        return self.call(0x98e60, self.hud, size_pointer, right)

    def control_key(self, key, shift=False):
        self.pressed = {0x10, 0x11} if shift else {0x11}
        self.call(self.key_slot, self.hud, key, r9=1)


def check_characters(sample):
    cases = (
        ((b"abcd", 2, 2), ord("X"), (b"abXcd", 3, 3)),
        ((b"abcd", 1, 3), 0x142, (b"aBd", 2, 2)),
        ((b"abcd", 3, 1), ord("!"), (b"a!d", 2, 2)),
        ((b"a" * 125, 125, 125), ord("!"), (b"a" * 125 + b"!", 126, 126)),
        ((b"a" * 125, 124, 124), ord("!"), (b"a" * 124 + b"!a", 125, 125)),
        ((b"a" * 125, 100, 1), ord("!"), (b"a!" + b"a" * 25, 2, 2)),
        ((b"a" * 126, 125, 1), ord("!"), (b"a" * 126, 125, 125)),
        ((b"a" * 127, 1, 125), ord("!"), (b"a" * 127, 1, 1)),
        ((b"abcd", 2, 2), 8, (b"acd", 1, 1)),
        ((b"abcd", 3, 1), 8, (b"ad", 1, 1)),
        ((b"abcd", 1, 3), 127, (b"ad", 1, 1)),
        ((b"aa\tbb  cc", 7, 7), 127, (b"aa\tcc", 3, 3)),
    )
    for start, value, expected in cases:
        sample.reset(*start)
        assert sample.character(value) == 1
        assert sample.snapshot() == expected, (start, value, sample.snapshot(), expected)

    sample.reset(b"abcd", 1, 3, opened=False)
    assert sample.character(ord("X")) == 0 and sample.snapshot() == (b"abcd", 1, 3)

    sample.reset(b"a" * 125, 0, 0)
    sample.put("Q", 0x49e570, sample.move_resolver)
    assert sample.character(ord("!")) == 1
    assert sample.secure_moves == [(1, 1, 0, 125)]
    assert sample.secure_results == [0x22]
    assert sample.get("I", sample.objects) == (0x22,)
    assert sample.snapshot() == (b"!", 1, 1)
    assert bytes(sample.cpu.mem_read(sample.draft + 2, 125)) == b"a" * 123 + b"\0\0"

    printable = range(0x20, 0x7f)
    for byte in range(256):
        start = b"abc", 2, 1
        sample.reset(*start)
        sample.message(0x102, byte | 0x4100)  # WM_CHAR
        if byte in printable:
            expected = b"a" + bytes([byte]) + b"c", 2, 2
        elif byte in (8, 127):
            expected = b"ac", 1, 1
        elif byte in (10, 13):
            expected = b"abc", 2, 2  # Records list is absent, so submit fails.
        else:
            expected = start
        assert sample.classified == [byte], byte
        assert sample.snapshot() == expected, (byte, sample.snapshot(), expected)
    return len(cases) + 2 + 256


def check_paste(sample):
    cases = (
        ((b"abcd", 2, 2), b"", (b"abcd", 2, 2), b"", []),
        ((b"abcd", 1, 3), b"", (b"ad", 1, 1), b"", []),
        ((b"abcd", 3, 1), b"", (b"ad", 1, 1), b"", []),
        ((b"abcd", 3, 1), b"x\0y", (b"axd", 2, 2), b"x\0y", [ord("x")]),
        ((b"abcd", 3, 1), b" A!\x1f\x7e\x7f\x80\xff\t\r\n9", (b"a A!?~??????9d", 13, 13),
         b" A!?~??????9", list(b" A!\x1f\x7e\x7f\x80\xff\t\r\n9")),
        ((b"abcd", 3, 1), b"x" * 1024, (b"a" + b"x" * 125 + b"d", 126, 126),
         b"x" * 1024, [ord("x")] * 125),
        ((b"abcd", 3, 1), b"x" * 1025, (b"abcd", 3, 1), b"x" * 1025, []),
        ((b"a" * 127, 32, 32), b"\x80", (b"a" * 127, 32, 32), b"\x80", []),
        ((b"a" * 127, 33, 32), b"\x80\t", (b"a" * 32 + b"?" + b"a" * 94, 33, 33),
         b"?\t", [0x80]),
    )
    full_sequence = ["open", "CF_TEXT", "lock", "unlock", "invalidate", "close"]
    for start, source, expected, filtered, classified in cases:
        sample.reset(*start)
        sample.paste(source)
        assert sample.clipboard_calls == full_sequence
        assert sample.snapshot() == expected, (start, source, sample.snapshot(), expected)
        assert sample.classified == classified
        assert bytes(sample.cpu.mem_read(sample.clipboard, len(source) + 1)) == filtered + b"\0"
        if not source and start[1] == start[2]:
            assert sample.transfers == [("move", sample.draft + 2, sample.draft + 2, 2),
                                        ("copy", sample.draft + 2, sample.clipboard, 0)]
        if len(source) > 1024:
            assert sample.transfers == []

    start = b"abcd", 3, 1
    sample.reset(*start)
    sample.paste(b"", available=False)
    assert sample.clipboard_calls == ["open", "CF_TEXT", "close"]
    assert sample.snapshot() == start
    sample.reset(*start, opened=False)
    sample.paste(b"x")
    assert sample.clipboard_calls == full_sequence
    assert sample.snapshot() == start and sample.transfers == []
    return len(cases) + 2


def check_cut_publication(image):
    sample = InputSample(image)
    clipboard_data = sample.objects + 0x900
    draft = (b"first second", 0, 5)
    cut = (b" second", 0, 0)

    def open_clipboard(*_):
        assert sample.arguments(1) == (sample.window,)
        sample.clipboard_calls.append(("open", sample.snapshot()))
        sample.result(failure != "open")

    def empty_clipboard(*_):
        sample.clipboard_calls.append(("empty", sample.snapshot()))
        sample.result(1)

    def copy_selection(*_):
        destination, capacity, source, count = sample.arguments(4)
        assert (capacity, source, count) == (256, sample.draft, 5)
        sample.cpu.mem_write(destination, bytes(sample.cpu.mem_read(source, count)))
        sample.result(0)

    def allocate(*_):
        assert sample.arguments(2) == (2, 6)  # GMEM_MOVEABLE, selection length plus NUL.
        sample.clipboard_calls.append(("allocate", sample.snapshot()))
        sample.result(0 if failure == "allocate" else sample.clipboard_handle)

    def lock(*_):
        assert sample.arguments(1) == (sample.clipboard_handle,)
        sample.result(clipboard_data)

    def write_clipboard_string(*_):
        destination, source = sample.arguments(2)
        assert destination == clipboard_data
        text = sample.c_string(source, 128)
        sample.cpu.mem_write(destination, text + b"\0")
        sample.result(destination)

    def publish(*_):
        assert sample.arguments(2) == (1, sample.clipboard_handle)  # CF_TEXT
        assert sample.c_string(clipboard_data, 6) == b"first"
        sample.clipboard_calls.append(("publish", sample.snapshot()))
        sample.result(0 if failure == "publish" else sample.clipboard_handle)

    for index, (slot, callback) in enumerate((
        (0x48da30, open_clipboard), (0x48d9a0, empty_clipboard), (0x49e568, copy_selection),
        (0x48d820, allocate), (0x48d828, lock), (0x48da48, publish),
    )):
        address = sample.exit + 0x400 + index * 0x10
        sample.put("Q", slot, address)
        sample.stub(address, callback)
    sample.stub(0x464410, write_clipboard_string)

    for key, failure, expected in ((0x43, None, draft), (0x58, None, cut), (0x58, "open", draft),
                                   (0x58, "allocate", cut), (0x58, "publish", cut)):
        sample.reset(*draft)
        sample.pressed = {0x11}
        sample.message(0x100, key)
        events = [("open", draft)]
        if failure != "open":
            events.extend((("empty", draft), ("allocate", expected)))
            if failure != "allocate":
                events.extend(("unlock", ("publish", expected)))
            events.append("close")
        assert sample.clipboard_calls == events, (key, failure, sample.clipboard_calls)
        assert sample.snapshot() == expected, (key, failure, sample.snapshot())
    return 5


def check_words(sample):
    cases = (
        (b"", (0,), (0,)),
        (b"   ", (0, 0, 0, 0), (3, 3, 3, 3)),
        (b" a-b\tc  d/e ", (0, 0, 1, 1, 1, 1, 1, 1, 1, 8, 8, 8, 8),
         (1, 8, 8, 8, 8, 8, 8, 8, 12, 12, 12, 12, 12)),
    )
    count = 0
    for text, left, right in cases:
        assert len(left) == len(right) == len(text) + 1
        for cursor, (previous, following) in enumerate(zip(left, right, strict=True)):
            for key, forward, expected in ((0x25, 0, previous), (0x27, 1, following)):
                sample.reset(text, cursor, cursor)
                assert sample.word(len(text), forward) == expected, (text, cursor, forward)
                sample.control_key(key, shift=True)
                assert sample.snapshot() == (text, expected, cursor)
                sample.reset(text, cursor, cursor)
                sample.control_key(key)
                assert sample.snapshot() == (text, expected, expected)
                count += 1

    sample.reset(b"aa\tbb  cc", 0, 0)
    sample.control_key(0x2e)
    assert sample.snapshot() == (b"\tbb  cc", 0, 0)
    sample.control_key(0x2e)
    assert sample.snapshot() == (b"  cc", 0, 0)
    return count + 2


def check_localized_editing(image):
    if sys.platform != "win32":
        return 0
    crt = ctypes.CDLL("msvcrt.dll")
    crt.setlocale.argtypes = (ctypes.c_int, ctypes.c_char_p)
    crt.setlocale.restype = ctypes.c_char_p
    for classify in (crt.isalnum, crt.isspace):
        classify.argtypes = (ctypes.c_int,)
        classify.restype = ctypes.c_int
    ctype = 2  # LC_CTYPE in the Windows CRT.
    original_locale = crt.setlocale(ctype, None)
    sample = InputSample(image, crt)
    codepage_1252 = b"English_United States.1252"
    words = b"A\xa0B"

    def prepare_words():
        assert crt.setlocale(ctype, b"English_United States.437")
        sample.reset(b"", 0, 0)
        sample.paste(words)
        assert sample.snapshot() == (words, 3, 3)
        assert crt.setlocale(ctype, codepage_1252)

    try:
        for locale, typed, pasted in (
            (b"C", (b"xy", 1, 1), b"???"),
            (codepage_1252, (b"x\xe9y", 2, 2), b"\xe9\xff?"),
        ):
            assert crt.setlocale(ctype, locale)
            sample.reset(b"xy", 1, 1)
            sample.message(0x102, 0x41e9)  # WM_CHAR with a nonzero high byte.
            assert sample.classified == [0xe9] and sample.snapshot() == typed
            sample.reset(b"old", 3, 0)
            sample.paste(b"\xe9\xff\x81")
            assert sample.classified == [0xe9, 0xff, 0x81] and sample.snapshot() == (pasted, 3, 3)

        prepare_words()
        sample.message(0x102, 127)  # Ctrl+Backspace
        assert sample.snapshot() == (b"A\xa0", 2, 2)
        sample.message(0x102, 127)
        assert sample.snapshot() == (b"", 0, 0)

        prepare_words()
        sample.control_key(0x25)  # Ctrl+Left uses a literal space.
        assert sample.snapshot() == (words, 0, 0)
        sample.control_key(0x2e)  # Ctrl+Delete
        assert sample.snapshot() == (b"\xa0B", 0, 0)
        sample.control_key(0x2e)
        assert sample.snapshot() == (b"", 0, 0)
    finally:
        assert crt.setlocale(ctype, original_locale)
    return 11


def check_missing_list(image, sample):
    sample.reset(b"pending", 4, 0)
    assert sample.get("Q", 0x49ec48) == (0,)
    assert sample.character(13) == 1
    assert sample.snapshot() == (b"pending", 4, 4)

    badge = BadgeSample(image, Viewport(1, 0, 2, 7, 8))
    cases = (
        (Frame(1000, 1), (1, 1, 1000)),
        (Frame(1300, -1), (0, 1, 1000)),  # Missing list hides the badge and retains its entrance time.
        (Frame(1600, 1), (1, 1, 1000)),
        (Frame(1800, 0), (0, 0, 0)),      # An empty list resets the entrance.
        (Frame(2000, 1), (1, 1, 2000)),
    )
    for frame, expected in cases:
        actual = badge.frame(frame)[:3]
        assert actual == expected, (frame, actual, expected)
    return len(cases)


def windows_crt_bytes(export):
    if sys.platform != "win32":
        return None
    try:
        function = getattr(ctypes.CDLL("msvcrt.dll"), export)
    except (OSError, AttributeError):
        return None
    function.argtypes = (ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t)
    function.restype = ctypes.c_int
    return function


def check_windows_move(sample, move):
    draft_capacity = 128

    def move_export(*_):
        destination, capacity, source, count = sample.arguments(4)
        destination -= sample.draft
        source -= sample.draft
        if not (0 <= destination < draft_capacity and max(capacity, count) <= draft_capacity - destination and
                0 <= source < draft_capacity and count <= draft_capacity - source):
            raise AssertionError((destination, capacity, source, count))
        draft = ctypes.create_string_buffer(bytes(sample.cpu.mem_read(sample.draft, draft_capacity)), draft_capacity)
        result = move(ctypes.byref(draft, destination), capacity, ctypes.byref(draft, source), count)
        sample.cpu.mem_write(sample.draft, draft.raw)
        sample.secure_moves.append((destination, capacity, source, count))
        sample.secure_results.append(result)
        sample.result(result)

    sample.move_export = sample.exit + 0x200
    sample.stub(sample.move_export, move_export)
    sample.put("Q", 0x49e570, sample.move_resolver)

    cases = 0
    for size in (63, 64, 100, 125):
        text = (b"ABCDEFGHIJKLMNOPQRSTUVWXYZ" * 5)[:size]
        positions = ((0, 0), (1, 1), (0, 2), (2, 0), (3, 7), (7, 3), (size - 1, size - 1), (size, size))
        for cursor, anchor in positions:
            first, last = sorted((cursor, anchor))
            suffix = size - last
            capacity = 126 - (first + suffix)
            cannot_shift = suffix > capacity
            end = last + int(cannot_shift)
            expected = (text[:first] + b"!" + text[end:], first + 1, first + 1)
            expected_moves = []
            expected_results = []
            if first != last:
                expected_moves.append((first, 127 - first, last, suffix + 1))
                expected_results.append(0)
            if suffix:
                expected_moves.append((first + 1, capacity, first, suffix))
                expected_results.append(ERANGE if cannot_shift else 0)

            sample.reset(text, cursor, anchor)
            assert sample.character(ord("!")) == 1
            case = (size, cursor, anchor)
            assert sample.snapshot() == expected, (case, sample.snapshot(), expected)
            assert sample.secure_moves == expected_moves, (case, sample.secure_moves, expected_moves)
            assert sample.secure_results == expected_results, (case, sample.secure_results, expected_results)
            assert sample.get("Q", 0x49e570) == (sample.move_export,)
            cases += 1
    return cases


def check_history_recall(sample, copy):
    assert sample.get("Q", 0x48dbe8) == sample.get("Q", 0x10c9610)
    entries = [b"X" * (length - 1) + b"!" for length in (125, 126, 127)]
    history = sample.objects + 0x100
    sources = [sample.strings + 0x300 + index * 128 for index in range(len(entries))]
    end = history + 8 * len(entries)
    sample.put("3Q", sample.hud + 0x1c0, history, history, end)
    for source, text in zip(sources, entries, strict=True):
        sample.cpu.mem_write(source, text + b"\0")
        sample.call(0x998e0, sample.hud, source)
    assert sample.get("Q", sample.hud + 0x1c8) == (end,)
    assert sample.get("3Q", history) == tuple(sources)
    sample.put("Q", sample.hud + 0x1d8, 0)
    sample.reset(b"fresh draft", 11, 0)

    calls = []

    def copy_entry(*_):
        dest, capacity, source, count = sample.arguments(4)
        assert (dest, capacity, count) == (sample.draft, 127, 0xffffffffffffffff)
        assert source in sources
        text = sample.c_string(source, 128)
        if copy is None:
            recalled = text[:capacity - 1]
            result = 80 if len(text) >= capacity else 0  # STRUNCATE
        else:
            buffer = ctypes.create_string_buffer(capacity)
            result = copy(buffer, capacity, ctypes.create_string_buffer(text), count)
            recalled = buffer.value
        sample.cpu.mem_write(dest, recalled + b"\0")
        sample.result(result)
        calls.append((len(text), result, len(recalled)))

    export = sample.exit + 0x300
    sample.put("Q", 0x48dbe8, export)
    sample.stub(export, copy_entry)
    for key, index in ((0x26, 2), (0x26, 1), (0x26, 0), (0x28, 1), (0x28, 2)):
        sample.call(sample.key_slot, sample.hud, key, r9=1)
        text = entries[index][:126]
        assert sample.snapshot() == (text, len(text), len(text))
        assert sample.get("Q", sample.hud + 0x1d8) == (len(entries) - index,)
        assert sample.c_string(sources[index], 128) == entries[index]
    assert calls == [(127, 80, 126), (126, 0, 126), (125, 0, 125), (126, 0, 126), (127, 80, 126)]

    sample.call(sample.key_slot, sample.hud, 0x28, r9=1)
    assert sample.snapshot() == (b"", 0, 0)
    assert sample.get("Q", sample.hud + 0x1d8) == (0,)
    assert len(calls) == 5
    return len(calls) + 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    move = windows_crt_bytes("memmove_s")
    copy = windows_crt_bytes("strncpy_s")
    for path in args.images:
        image = path.read_bytes()
        sample = InputSample(image)
        characters = check_characters(sample)
        pastes = check_paste(sample)
        words = check_words(sample)
        print(f"{path}: {characters} character, {pastes} clipboard, and {words} word cases passed")
        localized_cases = check_localized_editing(image)
        if localized_cases:
            print(f"  {localized_cases} editing transitions passed with Windows msvcrt locale changes")
        cuts = check_cut_publication(image)
        print(f"  {cuts} Ctrl+C/Ctrl+X transitions across clipboard open, allocation and publication passed")
        badge_frames = check_missing_list(image, sample)
        print(f"  Missing-list Enter and {badge_frames} unread badge transitions passed")
        print("  Long-line insertion passed capacity 1 and count 125 to memmove_s. "
              "The image fallback returned ERANGE and left a one-byte draft.")
        if move is not None:
            print(f"  Windows memmove_s export: {check_windows_move(sample, move)} insertion cases passed")
        backend = "Windows strncpy_s export" if copy is not None else "synthetic strncpy_s"
        print(f"  {check_history_recall(sample, copy)} history transitions passed with {backend}")


if __name__ == "__main__":
    main()
