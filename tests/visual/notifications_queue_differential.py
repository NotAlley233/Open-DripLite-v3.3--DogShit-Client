"""Replay original notification producers and queue cleanup on both images."""

import argparse
import ctypes
import sys
from itertools import product
import json
from pathlib import Path
import shlex
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R14, UC_X86_REG_RAX,
    UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDI,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def windows_count_formatter():
    if sys.platform != "win32":
        return None
    try:
        formatter = ctypes.CDLL("msvcrt.dll").vsprintf_s
    except (OSError, AttributeError):
        return None
    formatter.argtypes = (ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p)
    formatter.restype = ctypes.c_int
    return formatter


class QueueSample(Sample):
    def __init__(self, image):
        super().__init__(image)
        self.next_alloc = self.heap
        self.put("B", self.queue + 0x190, 1)
        self.put("Q", 0x48dc08, self.exit + 0x60)
        self.put("Q", 0x465eb8, self.exit + 0x70)
        self.stub(self.exit + 0x60, self.lowercase)
        self.stub(self.exit + 0x70, lambda *_: None)
        self.stub(0x4226e0, lambda *_: None)
        self.stub(0x4238d0, lambda *_: None)

    def take(self, size):
        assert size > 0
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert self.next_alloc < self.stack - 0x1000
        return address

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        address = self.take(size)
        self.cpu.mem_write(address, bytes(size))
        self.set(UC_X86_REG_RAX, address)

    def string(self, address):
        return bytes(self.cpu.mem_read(address, 128)).split(b"\0", 1)[0]

    def duplicate(self, *_):
        value = self.string(self.reg(UC_X86_REG_RCX)) + b"\0"
        address = self.take(len(value))
        self.cpu.mem_write(address, value)
        self.set(UC_X86_REG_RAX, address)

    def lowercase(self, *_):
        byte = self.reg(UC_X86_REG_RCX) & 255
        self.set(UC_X86_REG_RAX, bytes([byte]).lower()[0])

    def call(self, address, now, rdx=0, r8=0, r9=0):
        self.now = now
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.queue)
        self.set(UC_X86_REG_RDX, rdx)
        self.set(UC_X86_REG_R8, r8)
        self.set(UC_X86_REG_R9, r9)
        self.cpu.emu_start(address, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def push(self, now, title, message, glyph, kind, lowercase):
        self.put("B", self.config + 0x63d, lowercase)
        self.put("I", self.objects, kind)
        self.put("B", self.objects + 4, glyph)
        self.cpu.mem_write(self.strings, message.encode("ascii") + b"\0")
        if title is None:
            self.call(0xa7fb0, now, self.objects + 4, self.objects, self.strings)
        else:
            self.cpu.mem_write(self.strings + 0x80, title.encode("ascii") + b"\0")
            self.call(0x29890, now, self.objects, self.strings + 0x80, self.strings)
        self.cpu.mem_write(self.strings, bytes(0x100))

    def prune(self, now):
        self.call(0xa7bb0, now)

    def snapshot(self):
        entries = self.pointers(*self.get("2Q", self.queue + 0x98))
        result = []
        for entry in entries:
            glyph, kind, title, message, animation, expiring, countdown, duration = self.get(
                "B3xI3QB7x2Q", entry)
            result.append((animation, countdown, duration, kind, glyph, expiring, int(bool(title)),
                           self.string(title).decode("ascii") if title else "",
                           self.string(message).decode("ascii") if message else None))
        return result


class ProducerSample(QueueSample):
    def __init__(self, image, count_formatter=None):
        super().__init__(image)
        self.count_formatter = count_formatter
        self.formatted_counts = []
        self.put("Q", 0x49e588, self.exit + 0xb0)
        self.put("2Q", self.vtable + 0x20, self.exit + 0xc0, self.exit + 0xd0)
        self.stub(self.exit + 0xb0, self.format_count)
        self.stub(self.exit + 0xc0, self.update_module)
        self.stub(self.exit + 0xd0, self.record_change)

        # Status inputs stay synthetic; the four module-group resources are the live originals.
        templates = (b"Initial", b"Red", b"Yellow", b"Accent", b"Module has been enabled",
                     b"Module has been disabled", b"%d mods have been enabled", b"%d mods have been disabled")
        for index, template in enumerate(templates):
            wrapper = self.objects + 0x400 + index * 16
            text = self.strings + 0x400 + index * 0x80
            self.put("Q", self.queue + 0xe0 + index * 16, wrapper)
            self.put("Q", wrapper + 8, text)
            self.cpu.mem_write(text, template + b"\0")

    def format_count(self, *_):
        buffer = self.reg(UC_X86_REG_RCX)
        capacity = self.reg(UC_X86_REG_RDX)
        template = self.string(self.reg(UC_X86_REG_R8))
        count, = self.get("Q", self.reg(UC_X86_REG_R9))
        assert capacity == 128 and count <= 0xffffffff
        if self.count_formatter:
            output = ctypes.create_string_buffer(capacity)
            arguments = (ctypes.c_uint64 * 1)(count)
            result = self.count_formatter(output, capacity, template, arguments)
            message = output.value
        else:
            message = template % count
            result = len(message)
            if result >= capacity:
                result, message = -1, b""
        self.cpu.mem_write(buffer, message + b"\0")
        self.set(UC_X86_REG_RAX, result & 0xffffffff)
        self.formatted_counts.append((template, count, result))

    def update_module(self, *_):
        module = self.reg(UC_X86_REG_RCX)
        _, state = self.transitions[module]
        self.put("B", module + 0x84, state)

    def record_change(self, *_):
        module = self.reg(UC_X86_REG_RCX)
        index, state = self.transitions[module]
        assert self.reg(UC_X86_REG_RDX) == self.context
        assert self.reg(UC_X86_REG_R8) == state
        self.changes.append((index, state, self.pending_names()))

    def pending_names(self):
        groups = []
        for offset in (0xb0, 0xc8):
            start, end = self.get("2Q", self.queue + offset)
            groups.append(tuple(self.string(self.get("Q", slot)[0]) for slot in range(start, end, 8)))
        return tuple(groups)

    def collect(self, states):
        self.transitions = {}
        self.changes = []
        for index, (old, new) in enumerate(states):
            module = self.objects + index * 0x100
            wrapper = module + 0x90
            text = self.strings + index * 0x80
            name = f"Module {index}".encode("ascii")
            self.put("2Q", module, self.vtable, wrapper)
            self.put("Q", module + 0x18, text + 0x40)
            self.put("B", module + 0x84, old)
            self.put("Q", wrapper + 8, text)
            self.cpu.mem_write(text, name + b"\0")
            self.cpu.mem_write(text + 0x40, name.lower() + b"\0")
            self.put("Q", self.list + index * 8, module)
            self.transitions[module] = index, new

        # Enter the module-update loop inside the main frame with its saved registers set.
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RBP, 0)
        self.set(UC_X86_REG_RBX, self.context)
        self.set(UC_X86_REG_RDI, self.list)
        self.set(UC_X86_REG_R14, self.list + len(states) * 8)
        self.cpu.emu_start(0x2e9b0, 0x2e9e8, count=50000)
        assert self.reg(UC_X86_REG_RIP) == 0x2e9e8

    def notices(self):
        result = []
        for entry in self.pointers(*self.get("2Q", self.queue + 0x98)):
            glyph, kind, title, message = self.get("B3xI2Q", entry)
            result.append((kind, glyph, self.string(title) if title else None,
                           self.string(message) if message else None))
        return result


def check_status_producer(image, executable):
    status_notices = {
        2: (0x074a79e4, 0x3a, None, b"Red"),
        3: (0x19b0e80d, 0x3a, None, b"Yellow"),
        4: (0x78c8bfde, 0x2c, None, b"Accent"),
    }
    initial_notice = (0x3472a2e5, 0x2e, None, b"Initial")
    cases = list(product((0, 1, 2, 3, 4, 5, 0xffffffff), (False, True), ("missing", "empty", "present")))
    steps = []
    indices = []
    for state, latched, message in cases:
        steps.append(("reset", 0))
        if latched:
            steps.extend([("status", 0, 1, 1), ("flush", 900, False)])
        bit = 1 << max(state - 1, 0) if state <= 4 else 0
        status = ("status", 0, state, bit if message == "missing" else 0, bit if message == "empty" else 0)
        steps.append(status)
        indices.append(len(steps))
        steps.extend([("flush", 1000, False), ("flush", 1001, False), status, ("flush", 1002, False)])
    native = list(native_trace(executable, steps))
    for (state, latched, message), index in zip(cases, indices, strict=True):
        sample = ProducerSample(image)
        sample.put("I", sample.config + 4, state)
        sample.put("B", sample.queue + 0x190, latched)
        if state <= 4 and message != "present":
            offset = 0xe0 + max(state - 1, 0) * 16
            wrapper, = sample.get("Q", sample.queue + offset)
            if message == "missing":
                sample.put("Q", wrapper + 8, 0)
            else:
                text, = sample.get("Q", wrapper + 8)
                sample.put("B", text, 0)

        events = []
        for site, event in ((0xa7c10, "latch"), (0xa7c6d, "latch"), (0xa7fb0, "enqueue"), (0xa7ccc, "clear")):
            sample.cpu.hook_add(UC_HOOK_CODE, lambda *_, label=event: events.append(label), begin=site, end=site)

        case = state, latched, message
        notice = initial_notice if state in (0, 1) else status_notices.get(state)
        if notice and message != "present":
            notice = (*notice[:3], None if message == "missing" else b"")
        expected = []
        expected_events = []
        if not latched and state in (0, 1):
            if state == 0:
                expected.append(notice)
                expected_events.extend(("enqueue", "latch"))
            else:
                expected_events.append("latch")
                if message != "missing":
                    expected.append(notice)
                    expected_events.append("enqueue")
        elif state in status_notices and message != "missing":
            expected.append(notice)
            expected_events.append("enqueue")
        if state != 0:
            expected_events.append("clear")

        sample.prune(1000)
        assert events == expected_events, (case, events, expected_events)
        assert sample.get("I", sample.config + 4) == (0,), case
        assert sample.get("B", sample.queue + 0x190) == (latched or state in (0, 1),), case
        assert sample.notices() == expected, (case, sample.notices(), expected)
        assert sample.snapshot() == native[index], (case, sample.snapshot(), native[index])

        events.clear()
        if not latched and state not in (0, 1):
            expected.append(initial_notice)
            expected_events = ["enqueue", "latch"]
        else:
            expected_events = []
        sample.prune(1001)
        assert events == expected_events, (case, events, expected_events)
        assert sample.get("B", sample.queue + 0x190) == (1,), case
        assert sample.notices() == expected, (case, sample.notices(), expected)
        assert sample.snapshot() == native[index + 1], (case, sample.snapshot(), native[index + 1])

        events.clear()
        sample.put("I", sample.config + 4, state)
        expected_events = ["clear"] if state != 0 else []
        if state in status_notices and message != "missing":
            expected.append(notice)
            expected_events.insert(0, "enqueue")
        sample.prune(1002)
        assert events == expected_events, (case, events, expected_events)
        assert sample.get("I", sample.config + 4) == (0,), case
        assert sample.get("B", sample.queue + 0x190) == (1,), case
        assert sample.notices() == expected, (case, sample.notices(), expected)
        assert sample.snapshot() == native[index + 3], (case, sample.snapshot(), native[index + 3])
    return len(cases)


def check_module_producer(image):
    scenarios = (
        ((0, 0), (1, 1)),
        ((1, 0),),
        ((0, 1),),
        ((1, 0), (0, 1)),
        ((0, 1), (1, 0), (0, 1), (1, 0)),
        ((0, 1), (1, 0), (0, 1)),
        ((1, 0), (0, 1), (1, 0)),
    )
    cases = list(product((False, True), (False, True), scenarios))
    for lowercase, notice_enabled, states in cases:
        sample = ProducerSample(image)
        sample.put("B", sample.queue + 0x84, notice_enabled)
        sample.put("B", sample.config + 0x63d, lowercase)
        sample.collect(states)

        case = lowercase, notice_enabled, states
        enabled, disabled = [], []
        changes = []
        for index, (old, new) in enumerate(states):
            if old == new:
                continue
            if notice_enabled:
                name = f"Module {index}".encode("ascii")
                group = enabled if new else disabled
                group.append(name.lower() if lowercase else name)
            changes.append((index, new, (tuple(enabled), tuple(disabled))))
        assert sample.changes == changes, (case, sample.changes, changes)
        assert sample.pending_names() == (tuple(enabled), tuple(disabled)), case
        assert sample.notices() == [], case

        expected = []
        for singular, plural, names in (
            (b"Module has been enabled", b"%d mods have been enabled", enabled),
            (b"Module has been disabled", b"%d mods have been disabled", disabled),
        ):
            if names:
                title = names[0] if len(names) == 1 else None
                body = singular if title else plural % len(names)
                expected.append((0x78c8bfde, 0x20, title, body.lower() if lowercase else body))

        sample.prune(1000)
        assert sample.notices() == expected, (case, sample.notices(), expected)
        assert sample.pending_names() == ((), ()), case
        sample.prune(1001)
        assert sample.notices() == expected, (case, sample.notices(), expected)
    return len(cases)


def check_module_formatter(image, formatter):
    cases = (
        (2, b"%0127u", b"2".rjust(127, b"0"), 127),
        (2, b"%0128u", b"", -1),
        (0x100000002, b"%u", b"2", 1),
    )
    for group, resource in ((0xb0, 0x140), (0xc8, 0x150)):
        sample = ProducerSample(image, formatter)
        wrapper, = sample.get("Q", sample.queue + resource)
        text, = sample.get("Q", wrapper + 8)
        for count, template, body, result in cases:
            # Plural paths use the vector span; they do not dereference its name pointers.
            start = sample.list + 0x100
            sample.put("2Q", sample.queue + group, start, start + count * 8)
            sample.put("2Q", sample.queue + 0x98, 0, 0)
            sample.cpu.mem_write(text, template + b"\0")
            sample.formatted_counts.clear()
            sample.prune(1000)
            assert sample.formatted_counts == [(template, count & 0xffffffff, result)]
            assert sample.get("2Q", sample.queue + group) == (start, start)
            assert sample.notices() == [(0x78c8bfde, 0x20, None, body)]
    return 2 * len(cases)


def scenario():
    yield ("prune", 500)
    for i in range(19):
        title = (None, "", "Mixed CASE")[i % 3]
        message = ('BoDy "quoted"', "", "Line from host")[i % 3]
        yield ("push", 1000 + i % 4 * 25, title, message, 33 + i, i + 1, i % 2)
    for now in (3999, 4000, 4499, 4500, 4524, 4525, 4550, 4575, 4576):
        yield ("prune", now)
    yield ("push", 6000, None, "After empty", 32, 51, 0)
    yield ("prune", 9500)


def native_trace(executable, steps):
    commands = []
    for action, now, *args in steps:
        if action == "push":
            title, message, glyph, kind, lowercase = args
            commands.append(f"push {now} {int(title is not None)} {lowercase} {glyph} {kind} "
                            f"{json.dumps(title or '')} {json.dumps(message)}")
        elif action in ("collect", "roster"):
            active, lowercase, name = args
            commands.append(f"{action} {now} {int(active)} {int(lowercase)} {json.dumps(name)}")
        elif action == "flush":
            lowercase, = args
            commands.append(f"flush {now} {int(lowercase)}")
        elif action == "status":
            state, absent, *empty = args
            commands.append(f"status {now} {state} {absent} {empty[0] if empty else 0}")
        else:
            commands.append(" ".join(map(str, (action, now, *args))))
    proc = subprocess.run([executable.resolve()], input="\n".join(commands) + "\n", text=True,
                          stdout=subprocess.PIPE, check=True)
    lines = iter(proc.stdout.splitlines())
    for line in lines:
        entries = []
        for _ in range(int(line)):
            *fields, has_message, title, message = shlex.split(next(lines))
            entries.append((*map(int, fields), title, message if int(has_message) else None))
        yield entries


def check_native_module_producer(executable):
    def notice(now, title, message):
        return (now, now + 500, 2500, 0x78c8bfde, 0x20, 0, int(title is not None),
                title or "", message)

    first = [notice(1100, "fps counter", "Module has been enabled"),
             notice(1100, "HUD Notifications", "Module has been disabled")]
    second = [notice(1250, None, "3 mods have been enabled"),
              notice(1250, None, "2 mods have been disabled")]
    last = [notice(1300, "detailed fps", "module has been enabled")]
    cases = [
        (("flush", 1000, False), []),
        (("collect", 1050, False, False, "HUD Notifications"), []),
        (("collect", 1051, True, True, "FPS Counter"), []),
        (("flush", 1100, False), first),
        (("flush", 1150, False), first),
        (("collect", 1200, True, False, "FPS Counter"), first),
        (("collect", 1201, False, False, "HUD Notifications"), first),
        (("collect", 1202, True, False, "HUD Scale"), first),
        (("collect", 1203, False, False, "HUD Notifications"), first),
        (("collect", 1204, True, False, "HUD Accent"), first),
        (("flush", 1250, True), first + second),
        (("collect", 1280, True, False, "Detailed FPS"), first + second),
        (("flush", 1300, True), first + second + last),
        (("prune", 4600), second + last),
        (("prune", 4750), last),
        (("prune", 4800), []),
    ]
    trace = native_trace(executable, (step for step, _ in cases))
    for (step, expected), actual in zip(cases, trace, strict=True):
        assert actual == expected, (step, actual, expected)
    print(f"Native module batching: {len(cases)} matching queue snapshots")


def check_status_and_module_order(executable):
    steps = (
        ("collect", 900, True, False, "HUD"),
        ("status", 901, 2, 0),
        ("status", 902, 3, 0),
        ("flush", 1000, True),
        ("status-off", 1001),
        ("flush", 1050, False),
        ("status", 1051, 0, 0),
        ("flush", 1100, False),
        ("status-off", 1101),
        ("status", 1102, 1, 0),
        ("flush", 1150, False),
    )
    trace = list(native_trace(executable, steps))
    first = [
        (1000, 1500, 2500, 0x19b0e80d, 0x3a, 0, 0, "", "yellow"),
        (1000, 1500, 2500, 0x78c8bfde, 0x20, 0, 1, "hud", "module has been enabled"),
    ]
    initial = (1100, 1600, 2500, 0x3472a2e5, 0x2e, 0, 0, "", "Initial")
    assert trace[3:7] == [first] * 4
    assert trace[7:] == [first + [initial]] * 4


def check_queue_clocks(image, executable):
    sample = ProducerSample(image)
    sample.put("B", sample.queue + 0x84, 1)
    sample.put("I", sample.config + 4, 2)
    sample.collect(((0, 1), (1, 0)))

    posted = (10000, 10007, 10003)
    before_deadline = (10010, 10011, 10012)
    at_deadline = (13500, 13506, 13503)
    steps = (
        ("status", 0, 2, 0),
        ("collect", 0, True, False, "Module 0"),
        ("collect", 0, False, False, "Module 1"),
        ("flush-timed", len(posted), *posted),
        ("prune-timed", len(before_deadline), *before_deadline),
        ("prune-timed", len(at_deadline), *at_deadline),
    )
    native = list(native_trace(executable, steps))
    assert tuple(entry[0] for entry in native[3]) == posted
    assert native[3] == native[4]
    for index, readings in ((4, posted + before_deadline), (5, at_deadline)):
        sample.clock_samples = iter(readings)
        sample.prune(0)
        assert next(sample.clock_samples, None) is None
        assert sample.snapshot() == native[index], (sample.snapshot(), native[index])
    assert [entry[0] for entry in native[5]] == [10007]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    steps = list(scenario())
    trace = list(native_trace(args.executable, steps))
    check_native_module_producer(args.executable)
    check_status_and_module_order(args.executable)
    formatter = windows_count_formatter()
    for path in args.images:
        image = path.read_bytes()
        sample = QueueSample(image)
        for step, actual in zip(steps, trace, strict=True):
            action, *arguments = step
            (sample.push if action == "push" else sample.prune)(*arguments)
            expected = sample.snapshot()
            assert expected == actual, (step, expected, actual)
        print(f"{path}: {len(trace)} matching notification queue snapshots")
        status_cases = check_status_producer(image, args.executable)
        module_cases = check_module_producer(image)
        format_cases = check_module_formatter(image, formatter)
        check_queue_clocks(image, args.executable)
        print(f"{path}: {status_cases} status and {module_cases} module batching cases passed")
        backend = "Windows CRT" if formatter else "synthetic CRT"
        print(f"{path}: {format_cases} group count width and format boundaries passed with {backend}")
        print(f"{path}: independent enqueue and per-record prune clocks matched")


if __name__ == "__main__":
    main()
