"""Replay #2 association publication and activity callbacks from both images."""

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path
import struct

from unicorn import UC_HOOK_MEM_WRITE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R12, UC_X86_REG_R15, UC_X86_REG_RAX,
    UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM6,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


EVENT = 0xCE4F0
DISABLE = 0xCE4C0
ACTION = 0xCD5D4
PRIOR_ID = 17
CANDIDATE_ID = 42


@dataclass(frozen=True)
class Case:
    name: str
    writes: tuple[int, ...]
    initial_count: int = 1
    interaction: bool = True
    has_player: bool = True
    has_candidate: bool = True
    cached_id: int = CANDIDATE_ID
    delay: float = 0
    higher_id: int = -1
    lower_id: int = -1
    entry: int = EVENT


CASES = (
    Case("first", (), initial_count=0),
    Case("defer", (), delay=2),
    Case("invalid-frame", (-1,), has_player=False),
    Case("ineligible", (-1,), interaction=False),
    Case("no-candidate", (-1, -1), has_candidate=False),
    Case("cached-id", (CANDIDATE_ID,)),
    Case("bridge-id", (CANDIDATE_ID,), cached_id=-1),
    Case("same-id", (CANDIDATE_ID,), higher_id=CANDIDATE_ID, lower_id=7),
    Case("higher-slot", (CANDIDATE_ID, -1), higher_id=7),
    Case("lower-slot", (CANDIDATE_ID,), lower_id=7),
    Case("disable", (-1,), entry=DISABLE),
)


class SecondaryAssociationSample(Sample):
    module = Sample.base + 0x10000
    player = Sample.objects
    target = Sample.objects + 0x300
    association_slot = Sample.hud + 0xA0

    def __init__(self, image):
        super().__init__(image)
        selection, = struct.unpack_from("<i", image, 0x49E208)
        assert selection in (15, 54), selection
        self.put("Q", 0x465210, self.base + 0xF0)
        self.put("i", self.base + 0xF0, selection)
        self.put("Q", 0x49EE00, self.hud)

        bridge, vtable = self.vtable + 0x400, self.vtable + 0x800
        self.put("Q", self.player, bridge)
        self.put("Q", self.target, bridge)
        self.put("Q", bridge, vtable)
        self.put("Q", vtable + 0x30, self.exit + 0x100)
        self.stub(self.exit + 0x100, lambda *_: self.float_result(1.0))
        self.put("Q", vtable + 0x1C8, self.exit + 0x110)
        self.stub(self.exit + 0x110, lambda *_: self.set(UC_X86_REG_RAX, CANDIDATE_ID))
        self.put("B", self.player + 0x195, 1)

        self.put("Q", self.context + 0x110, self.list)
        self.put("Q", self.context + 0x120, self.window)
        self.put("2Q", self.context + 0x10, self.context + 0x110, self.context + 0x118)
        self.put("Q", self.context + 0x28, self.context + 0x120)
        self.put("i", self.config + 0x36C, 1)
        self.put("i", self.config + 0x374, 1)
        self.candidate = 0
        self.writes = []
        self.stub(0xE95B0, self.select_candidate)
        self.stub(ACTION, lambda *_: self.cpu.emu_stop())
        self.cpu.hook_add(UC_HOOK_MEM_WRITE, self.record_write,
                          begin=self.association_slot, end=self.association_slot + 3)

    def select_candidate(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.candidate, 0)

    def record_write(self, _cpu, _access, address, size, value, _data):
        assert address == self.association_slot and size == 4
        self.writes.append(value if value < 2**31 else value - 2**32)

    def run(self, case):
        self.candidate = self.target if case.has_candidate else 0
        self.put("Q", self.context + 0x118, self.player if case.has_player else 0)
        self.put("B", self.context + 0x64, case.interaction)
        self.put("i", self.target + 0xE0, case.cached_id)
        self.put("i", self.module + 0x102FC, case.initial_count)
        self.put("f", self.module + 0x10320, case.delay)
        self.put("6i", self.hud + 0x94, -1, -1, case.lower_id, PRIOR_ID, case.higher_id, -1)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.writes.clear()
        self.cpu.emu_start(case.entry, self.exit, count=1000)
        assert self.reg(UC_X86_REG_RIP) in (self.exit, ACTION), case
        assert tuple(self.writes) == case.writes, (case, self.writes)
        expected = case.writes[-1] if case.writes else PRIOR_ID
        assert self.get("i", self.association_slot) == (expected,), case
        if case.cached_id == -1:
            assert self.get("i", self.target + 0xE0) == (CANDIDATE_ID,), case


class ActivitySample(Sample):
    module = SecondaryAssociationSample.module
    callback_address = Sample.exit + 0x100
    library_name_stub = Sample.exit + 0x110
    window_classes = (Sample.strings, Sample.strings + 0x10)
    symbol_token = Sample.strings + 0x20
    hwnd, previous_proc = 0x1111, 0x2222

    def __init__(self, image):
        super().__init__(image)
        self.events = []
        self.now = 2500
        self.cursor = (-3, -10)
        self.stub(self.callback_address, self.after_window_callback)
        self.stub(self.library_name_stub, self.library_name)
        self.stub(0x89130B, self.export_token)
        self.stub(0x42E281, lambda *_: None)
        self.stub(0x4226E0, lambda *_: None)
        self.stub(0x4643E0, self.fill)

        random_vtable = self.vtable + 0x400
        self.put("Q", self.module + 0xF870, random_vtable)
        for index, (slot, import_slot, callback) in enumerate((
            (0x48D7E0, 0x10C9208, self.module_handle), (0x48D7F0, 0x10C9218, self.export_address),
            (0x48D9B0, 0x10C93D8, self.find_window), (0x48DA50, 0x10C9478, self.install_window_proc),
            (0x48D9D0, 0x10C93F8, self.cursor_position), (0x48D990, 0x10C93B8, self.call_previous_proc),
            (0x48D9B8, 0x10C93E0, self.physical_button),
            (random_vtable + 0x10, None, self.sample_delay),
        )):
            if import_slot is not None:
                pointer, = self.get("Q", slot)
                assert pointer and self.get("Q", import_slot) == (pointer,), hex(slot)
            address = self.exit + 0x120 + 0x10 * index
            self.put("Q", slot, address)
            self.stub(address, callback)
        for offset, name, size in ((0x102D8, "saved", 8), (0x10330, "publish", 8),
                                   (0x102D2, "left latch", 1), (0x102FC, "reset count", 4)):
            self.observe_write(self.module + offset, size, name)
        self.observe_write(self.heap, 8, "queue", entry=0xE6790)

    def observe_write(self, address, width, name, entry=None):
        def observe(_cpu, _access, location, size, value, _data):
            if entry is not None and self.reg(UC_X86_REG_RIP) != entry:
                return
            assert (location, size) == (address, width)
            self.events.append((name, value))
        self.cpu.hook_add(UC_HOOK_MEM_WRITE, observe, begin=address, end=address + width - 1)

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert size in (24, 48, 96) and self.next_alloc < self.stack - 0x1000
        self.cpu.mem_write(address, bytes(size))
        self.set(UC_X86_REG_RAX, address)

    def fill(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        value = self.reg(UC_X86_REG_RDX) & 0xFF
        self.cpu.mem_write(address, bytes([value]) * self.reg(UC_X86_REG_R8))
        self.set(UC_X86_REG_RAX, address)

    def library_name(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0x467129
        self.set(UC_X86_REG_RAX, 0x467129)

    def export_token(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0x46712E
        # Only the address of the encoded name is available in the capture.
        self.set(UC_X86_REG_RAX, self.symbol_token)

    def module_handle(self, *_):
        assert self.get("5s", self.reg(UC_X86_REG_RCX)) == (b"glfw\0",)
        self.events.append(("lookup module",))
        self.set(UC_X86_REG_RAX, self.library)

    def export_address(self, *_):
        assert (self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX)) == (self.library, self.symbol_token)
        self.events.append(("lookup export",))
        self.set(UC_X86_REG_RAX, self.export)

    def find_window(self, *_):
        name = self.reg(UC_X86_REG_RCX)
        assert self.reg(UC_X86_REG_RDX) == 0 and name in self.window_classes
        self.events.append(("find window", name))
        self.set(UC_X86_REG_RAX, self.hwnd if name == self.matching_class else 0)

    def install_window_proc(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.hwnd
        assert self.reg(UC_X86_REG_RDX) & 0xFFFFFFFF == 0xFFFFFFFC
        assert self.reg(UC_X86_REG_R8) == 0xE82C0
        self.events.append(("replace window proc",))
        self.set(UC_X86_REG_RAX, self.previous_proc if self.replace_succeeds else 0)

    def cursor_position(self, *_):
        self.events.append(("cursor",))
        self.put("2i", self.reg(UC_X86_REG_RCX), *self.cursor)
        self.set(UC_X86_REG_RAX, 1)

    def call_previous_proc(self, *_):
        assert (self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX)) == (self.previous_proc, self.hwnd)
        message = self.reg(UC_X86_REG_R8)
        wparam = self.reg(UC_X86_REG_R9)
        lparam, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        self.events.append(("previous window proc", message, wparam, lparam))
        self.set(UC_X86_REG_RAX, 0)

    def after_window_callback(self, *_):
        self.events.append(("callback", self.get("Q", self.module + 0x10330)[0]))

    def physical_button(self, *_):
        key = self.reg(UC_X86_REG_RCX)
        assert key in (1, 2)
        self.events.append(("read button", key))
        self.set(UC_X86_REG_RAX, self.buttons[key - 1])

    def sample_delay(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.module + 0xF870
        self.events.append(("sample delay",))
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<d", self.random_sample), "little"))

    def invoke(self, entry, end):
        self.cpu.emu_start(entry, end, count=1000)
        assert self.reg(UC_X86_REG_RIP) == end, hex(entry)

    def check_callback_binding(self, library, export):
        self.library, self.export = library, export
        self.events.clear()
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_R12, self.library_name_stub)
        self.set(UC_X86_REG_XMM6, 0)
        self.invoke(0x3FE85, 0x3FE8C)
        assert self.get("2Q", self.module + 0x102D8) == (0, 0)
        self.invoke(0x3FF4A, 0x3FFCB)
        expected = [("saved", 0), ("lookup module",)]
        if library:
            expected.append(("lookup export",))
        assert self.events == expected, self.events
        assert self.get("2Q", self.module + 0x102D8) == (0, export)

    def check_window_binding(self, matching_class, replace_succeeds):
        self.matching_class = matching_class
        self.replace_succeeds = replace_succeeds
        self.put("4Q", 0x4A4EB0, *self.window_classes, 0, 0)
        self.events.clear()
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.invoke(0xE81E0, self.exit)
        expected = [("find window", self.window_classes[0])]
        if matching_class != self.window_classes[0]:
            expected.append(("find window", self.window_classes[1]))
        if matching_class:
            expected.append(("replace window proc",))
        assert self.events == expected, self.events
        assert self.get("2Q", 0x4A4EC0) == ((self.hwnd, self.previous_proc)
                                            if matching_class and replace_succeeds else (0, 0))

    def check_activity(self, hwnd, previous_proc, callback, queue=True, saved=1666, random_sample=0.5, delay=105):
        published = 1222
        self.now = 2500
        self.cursor = (-3, -10)
        self.random_sample = random_sample
        self.events.clear()
        self.put("2Q", 0x4A4EC0, hwnd, previous_proc)
        self.put("Q", 0x4A4EA0, self.queue if queue else 0)
        self.put("3Q", self.queue + 0x18, self.heap, self.heap, self.heap + 24)
        self.put("B", self.module + 0x102D2, 1)
        self.put("2Q", self.module + 0x102D8, saved, self.callback_address if callback else 0)
        self.put("i", self.module + 0x102FC, 9)
        self.put("Q", self.module + 0x10330, published)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RSI, self.module)
        self.invoke(0xCD649, 0xCD6D6)

        expected = []
        if hwnd and previous_proc:
            published = saved
            expected.extend((("cursor",), ("previous window proc", 0x201, 1, 0xFFFFFFFFFFF6FFFD), ("publish", saved)))
        expected.append(("left latch", 0))
        if callback:
            expected.append(("callback", published))
        expected.append(("sample delay",))
        if queue:
            deadline = self.now + delay
            assert self.get("QiBB2xi", self.heap) == (deadline, 1, 0, 0, 1)
            expected.append(("queue", deadline))
        expected.append(("reset count", 0))
        assert self.events == expected, self.events
        assert self.get("Q", self.queue + 0x20) == (self.heap + (24 if queue else 0),)
        assert self.get("Q", self.module + 0x102D8) == (saved,)
        assert self.get("Q", self.module + 0x10330) == (published,)

    def window_records(self):
        first, last = self.get("2Q", self.queue + 0x18)
        return [self.get("QiBB2xi", address) for address in range(first, last, 24)]

    def set_window_records(self, records):
        self.put("3Q", self.queue + 0x18, self.heap, self.heap + 24 * len(records), self.heap + 24 * 8)
        for index, record in enumerate(records):
            self.put("QiBB2xi", self.heap + 24 * index, *record)

    def dispatch(self, now, flags=(1, 0, 0), missing=None, other_queues=False):
        self.now = now
        self.cursor = (-4, -11)
        self.next_alloc = self.base + 0x21000
        self.put("2Q", 0x4A4EC0, 0 if missing == "window" else self.hwnd, self.previous_proc)
        self.put("3Q", self.context + 0x110, 0 if missing == "world" else self.list,
                 0 if missing == "player" else self.objects, 0 if missing == "settings" else self.window)
        self.put("2Q", self.objects + 0x28, self.window, 0)
        self.put("2Q", self.context + 0x10, self.context + 0x110, self.context + 0x118)
        self.put("Q", self.context + 0x28, self.context + 0x120)
        self.put("B2x2B", self.context + 0x64, *flags)
        for offset, address in ((0, self.heap + 0x100), (0x30, self.heap + 0x120)):
            self.put("3Q", self.queue + offset, address, address + 16 * other_queues, address + 16)
        self.events.clear()
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.context)
        self.invoke(0xE6EE0, self.exit)

    def check_release_dispatch(self):
        release = (2605, 1, 0, 0, 1)
        release_message = ("previous window proc", 0x202, 1, 0xFFF5FFFC)
        press_message = ("previous window proc", 0x201, 1, 0xFFF5FFFC)
        self.check_activity(self.hwnd, self.previous_proc, False)
        self.dispatch(2604)
        assert self.events == [("cursor",)] and self.window_records() == [release]
        self.dispatch(2605)
        assert self.events == [("cursor",), release_message] and self.window_records() == []
        self.dispatch(2606)
        assert self.events == [("cursor",)] and self.window_records() == []

        future = [(3000, 1, 0, 0, 1), (2900, 1, 1, 0, 1)]
        self.set_window_records((future[0], release, future[1], (2500, 1, 1, 0, 1)))
        self.dispatch(2605)
        assert self.events == [("cursor",), release_message, press_message]
        assert self.window_records() == future

        for flags in ((0, 1, 0), (0, 0, 1)):
            self.set_window_records((release,))
            self.dispatch(2605, flags)
            assert self.events == [("cursor",), release_message] and self.window_records() == []

        for missing in (None, "window", "world", "player", "settings"):
            self.set_window_records((release, *future))
            self.cpu.mem_write(0x49E230, bytes(512))
            self.dispatch(2605, flags=(bool(missing), 0, 0), missing=missing, other_queues=True)
            assert self.events == [] and self.window_records() == []
            for offset in (0, 0x30):
                beginning, end = self.get("2Q", self.queue + offset)
                assert beginning == end
            assert self.cpu.mem_read(0x49E230, 512) == b"\xff" * 512

    def call_button_helper(self, entry, second_arg, third_arg=0, window=True):
        self.cursor = (-3, -10)
        self.events.clear()
        self.put("2Q", 0x4A4EC0, self.hwnd if window else 0, self.previous_proc)
        self.put("Q", self.module + 0x102D8, 1666)
        self.put("Q", self.module + 0x10330, 1222)
        self.invoke_button_helper(entry, second_arg, third_arg)

    def invoke_button_helper(self, entry, second_arg=0, third_arg=0):
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, second_arg), (UC_X86_REG_R8, third_arg)):
            self.set(register, value)
        self.invoke(entry, self.exit)

    def immediate_message(self, message, wparam):
        return (("cursor",), ("previous window proc", message, wparam, 0xFFFFFFFFFFF6FFFD), ("publish", 1666))

    def check_cleanup(self):
        # Saved left/right bytes, left/right cleanup latches, then the arm byte.
        for request_left, state, physical, window, after, expected in (
            (1, (0, 1, 0, 0, 0), (0x8001, 1), True, (0, 1, 0, 0, 0), ()),
            (1, (0, 1, 1, 1, 1), (0x8001, 1), True, (0, 1, 1, 1, 1), ()),
            (1, (0, 1, 0, 0, 1), (0x8001, 1), True, (1, 0, 1, 1, 1),
             (("read button", 1), *self.immediate_message(0x201, 1), ("left latch", 1),
              ("read button", 2), *self.immediate_message(0x205, 2))),
            (0, (1, 0, 0, 0, 1), (1, 0x8001), True, (1, 1, 0, 1, 1),
             (("read button", 2), *self.immediate_message(0x204, 2))),
            (1, (1, 0, 0, 1, 1), (1, 0), False, (0, 0, 1, 1, 1),
             (("read button", 1), ("left latch", 1))),
            (1, (0, 0, 0, 0, 1), (1, 1), True, (0, 0, 1, 1, 1),
             (("read button", 1), ("left latch", 1), ("read button", 2))),
        ):
            self.buttons = physical
            self.put("5B", self.module + 0x102D0, *state)
            self.call_button_helper(0xCDE90, request_left, window=window)
            assert tuple(self.events) == expected, (state, self.events)
            assert self.get("5B", self.module + 0x102D0) == after
            published = 1666 if ("publish", 1666) in expected else 1222
            assert self.get("Q", self.module + 0x10330) == (published,)

        # The images expose this helper's behavior, but its caller remains unknown.
        for right, pressed, message in ((0, 0, 0x202), (0, 1, 0x201), (1, 0, 0x205), (1, 1, 0x204)):
            self.call_button_helper(0xCDDF0, right, pressed)
            assert tuple(self.events) == self.immediate_message(message, right + 1)

    def check_activity_readers(self, now, recent):
        self.put("Q", self.context + 0x50, now)
        consumer = self.objects
        for register, value in ((UC_X86_REG_RDI, self.context), (UC_X86_REG_RSI, consumer),
                                (UC_X86_REG_R12, self.base), (UC_X86_REG_RSP, self.stack)):
            self.set(register, value)
        self.put("QBB", consumer + 0xB20, 4, 0, 1)
        self.invoke(0x4FE1C, 0x4FE8C)
        assert self.get("QBB", consumer + 0xB20) == (0 if recent else 5, 1, recent)

        self.set(UC_X86_REG_RBP, self.base)
        self.put("I", consumer + 0xAD8, 4)
        self.invoke(0x5EDD1, 0x5EE11)
        assert self.get("I", consumer + 0xAD8) == (0 if recent else 4,)

        self.set(UC_X86_REG_R15, self.config)
        self.invoke(0xC0B58, 0xC0B9A if recent else 0xC0B2C)

        for register, value in ((UC_X86_REG_RDI, self.base), (UC_X86_REG_RSI, self.context),
                                (UC_X86_REG_R12, self.config), (UC_X86_REG_RBX, consumer),
                                (UC_X86_REG_RCX, 1)):
            self.set(register, value)
        self.put("I", consumer + 0xA84, 4)
        self.invoke(0xCE7DF, 0xCE83A)
        assert self.get("I", consumer + 0xA84) == (0 if recent else 5,)

    def check_activity_publication_flow(self):
        saved_time = self.module + 0x102D8
        activity_time = self.module + 0x10330
        button_state = self.module + 0x102D0
        association_id = self.hud + 0xA0
        stamp = 1666
        self.put("Q", 0x49ECB8, self.module)
        self.put("Q", 0x49EE00, self.hud)
        self.put("B", self.config + 0x325, 1)
        self.put("B", self.config + 0x360, 1)
        self.put("B", self.config + 0x3BD, 0)
        self.buttons = (0, 0)

        # The fixture supplies the saved stamp, which the original callback publishes.
        self.check_activity(self.hwnd, self.previous_proc, False, saved=stamp)
        self.check_activity_readers(stamp + 200, True)
        self.check_activity_readers(stamp + 201, False)

        self.put("Q", saved_time, 0)
        self.put("5B", button_state, 1, 0, 0, 0, 0)
        self.put("i", association_id, CANDIDATE_ID)
        self.events.clear()
        self.invoke_button_helper(DISABLE)
        assert self.events == []
        assert self.get("i", association_id) == (-1,)
        assert self.get("Q", activity_time) == (stamp,)
        self.check_activity_readers(stamp + 200, True)

        self.put("B", button_state + 4, 1)
        self.events.clear()
        self.invoke_button_helper(DISABLE)
        assert [event for event in self.events if event[0] == "publish"] == [("publish", 0)]
        assert self.get("5B", button_state) == (0, 0, 1, 1, 1)
        assert self.get("Q", activity_time) == (0,)
        self.check_activity_readers(stamp + 200, False)
        self.check_activity_readers(200, True)
        self.check_activity_readers(201, False)

        self.put("Q", saved_time, stamp)
        self.events.clear()
        self.invoke_button_helper(DISABLE)
        assert self.events == []
        assert self.get("Q", saved_time) == (stamp,)
        assert self.get("Q", activity_time) == (0,)

    def run_checks(self):
        for library, export in ((0, 0), (1, 0), (1, self.callback_address)):
            self.check_callback_binding(library, export)
        for name, succeeds in ((self.window_classes[0], True), (self.window_classes[1], True),
                               (0, True), (self.window_classes[0], False)):
            self.check_window_binding(name, succeeds)
        for hwnd in (0, self.hwnd):
            for previous_proc in (0, self.previous_proc):
                for callback in (False, True):
                    self.check_activity(hwnd, previous_proc, callback)
        self.check_activity(self.hwnd, self.previous_proc, True, queue=False)
        self.check_activity(self.hwnd, self.previous_proc, True, saved=0)
        for sample, delay in ((-0.1, 60), (0.0, 60), (0.499, 104), (0.999, 149), (1.0, 150), (1.1, 150)):
            self.check_activity(self.hwnd, self.previous_proc, False, random_sample=sample, delay=delay)
        self.check_release_dispatch()
        self.check_cleanup()
        self.check_activity_publication_flow()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    for path in parser.parse_args().images:
        image = path.read_bytes()
        sample = SecondaryAssociationSample(image)
        for case in CASES:
            sample.run(case)
        print(f"{path}: {len(CASES)} publication cases matched")
        ActivitySample(image).run_checks()
        print(f"{path}: 3 callback binding, 4 window binding, 17 activity, 11 release dispatch, "
              "6 cleanup, and 4 isolated window helper cases matched; "
              "publication and cleanup verified across 4 activity readers")


if __name__ == "__main__":
    main()
