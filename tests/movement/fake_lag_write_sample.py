"""Replay the outgoing native-write dispatcher in both original captures."""

import argparse
import sys
from pathlib import Path
import subprocess
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class Case(NamedTuple):
    name: str
    calls: tuple
    remaining: int = 2
    permission: bool = True
    active: bool = False
    alternate: bool = False
    delay: int = 7
    expected_release: int = 1
    other_remaining: int = 0
    other_mode: int = 0
    description: str = "match"
    guard: bool = True
    queue: bool = True
    flush: bool = False
    valid_context: bool = True
    enabled: bool = True
    earlier_write: bool = False


class WriteSample(Sample):
    guard = Sample.base + 0x12000
    writes = Sample.base + 0x13000
    permission = Sample.base + 0x14000
    trail = Sample.base + 0x15000
    other = Sample.base + 0x16000
    env = Sample.base + 0x17000
    reply = Sample.base + 0x18000
    match_text = Sample.base + 0x19000
    earlier = Sample.base + 0x1A000
    native_write = Sample.exit + 0x100
    current_thread = Sample.exit + 0x110
    describe_thread = Sample.exit + 0x120
    free_description = Sample.exit + 0x130

    def __init__(self, image):
        super().__init__(image)
        self.now = 100
        self.put("Q", 0x465678, self.permission)
        self.put("Q", 0x49ead8, self.context)
        self.put("Q", 0x49ec08, self.context + 0x300)
        self.put("Q", self.context + 0x318, self.native_write)
        self.put("B", self.guard + 0x14, 1)
        self.put("Q", 0x48d7c8, self.current_thread)
        self.put("Q", 0x48d888, self.free_description)
        self.put("Q", 0x49ec28, self.match_text)
        self.cpu.mem_write(self.match_text, "Synthetic IO\0".encode("utf-16-le"))
        self.put("2Q", self.objects, self.trail, self.other)
        for module, callback in ((self.trail, 0x7f230), (self.other, 0x9dae0)):
            self.put("Q", module, module + 0x100)
            self.put("Q", module + 0x110, 0x49070)
            self.put("Q", module + 0x1a0, callback)
        self.put("Q", self.env, self.env + 0x200)
        self.put("Q", self.env + 0x2b0, self.exit + 0x140)
        self.put("Q", self.writes + 0x10, self.earlier)
        self.put("Q", self.earlier, self.earlier + 0x100)
        self.put("Q", self.earlier + 0x100, self.earlier + 0x200)
        for address in (0x42ba20, 0x42ba70, 0x42b890, 0x4226e0, self.exit + 0x140):
            self.stub(address, lambda *_: None)
        self.stub(0x3da90, self.directory)
        self.stub(0x36270, self.enqueue)
        self.stub(0x36130, lambda *_: self.calls.append("flush-all"))
        self.stub(self.native_write, self.write)
        self.stub(self.current_thread, lambda *_: self.set(UC_X86_REG_RAX, 123))
        self.stub(self.describe_thread, self.description)
        self.stub(self.free_description, lambda *_: self.calls.append("free"))
        self.stub(0x464460, self.contains)

    def directory(self, *_):
        self.calls.append("query")
        self.put("3Q", self.reg(UC_X86_REG_RCX), self.objects, self.objects + 16, self.objects + 16)

    def enqueue(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        length, = self.get("i", stack + 0x28)
        delay, = self.get("q", stack + 0x30)
        self.calls.append(("queue", length, delay))
        self.set(UC_X86_REG_RAX, length)

    def write(self, *_):
        length, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x28)
        assert self.reg(UC_X86_REG_RCX) == self.env
        self.calls.append(("write", length))
        self.set(UC_X86_REG_RAX, 37)

    def description(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 123
        self.put("Q", self.reg(UC_X86_REG_RDX), self.reply)
        self.set(UC_X86_REG_RAX, 0xffffffff if self.case.description == "error" else 0)

    def contains(self, *_):
        def wide(address):
            return self.cpu.mem_read(address, 128).decode("utf-16-le").split("\0")[0]

        description = self.reg(UC_X86_REG_RCX)
        index = wide(description).find(wide(self.reg(UC_X86_REG_RDX)))
        self.set(UC_X86_REG_RAX, description + 2 * index if index >= 0 else 0)

    def replay(self, case):
        self.calls = []
        self.case = case
        text = {"match": "Synthetic IO #1", "miss": "Different thread"}.get(case.description, "")
        self.cpu.mem_write(self.reply, text.encode("utf-16-le").ljust(128, b"\0"))
        self.put("Q", 0x49ec10, self.guard if case.guard else 0)
        self.put("Q", 0x49ec18, self.writes if case.queue else 0)
        self.put("Q", 0x49ec20, 0 if case.description == "unavailable" else self.describe_thread)
        self.put("2Q", self.writes + 0x28, 0, case.earlier_write)
        self.put("B", self.writes + 0x38, case.flush)
        self.put("2Qi4xq", self.earlier + 0x200, self.earlier + 0x300, self.earlier + 0x400, 31, 95)
        self.put("I", self.context + 0x20, 0x2c981288 if case.valid_context else 0)
        self.put("B", self.permission, case.permission)
        self.put("B", self.trail + 0x84, case.enabled)
        self.put("i", self.trail + 0xaf8, case.remaining)
        self.put("B", self.trail + 0xaf5, case.active)
        self.put("B", self.config + 0x1cb, case.alternate)
        self.put("i", self.config + 0x1e0, case.delay)
        self.put("B", self.other + 0x84, bool(case.other_remaining or case.other_mode))
        self.put("i", self.other + 0xaa8, case.other_remaining)
        self.put("i", self.other + 0xa90, case.other_mode)
        self.put("i", self.config + 0x1f0, 9)
        self.put("Q", self.stack, self.exit)
        self.put("i", self.stack + 0x28, 64)
        for register, value in zip(
            (UC_X86_REG_RSP, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9),
            (self.stack, self.env, self.env + 0x100, self.env + 0x400, self.env + 0x500),
            strict=True,
        ):
            self.set(register, value)
        self.cpu.emu_start(0x35d80, self.exit, count=3000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        release, = self.get("i", self.trail + 0xaf8)
        other_release, = self.get("i", self.other + 0xaa8)
        flush, = self.get("B", self.writes + 0x38)
        expected_other = max(0, case.other_remaining - int(case.permission))
        expected_return = 64 if case.calls[-1][0] == "queue" else 37
        assert (tuple(self.calls), release, other_release, flush, self.reg(UC_X86_REG_RAX)) == (
            case.calls, case.expected_release, expected_other, 0, expected_return
        ), (case, self.calls, release, other_release, flush)


class RawWriteSample(Sample):
    guard = Sample.base + 0x12000
    writes = Sample.base + 0x13000
    env = Sample.base + 0x14000
    other_env = Sample.base + 0x15000
    class_arg = Sample.base + 0x16000
    other_class = Sample.base + 0x17000
    fd = Sample.base + 0x18000
    buffer = Sample.base + 0x19000
    queue_heap = Sample.base + 0x50000
    native_write = Sample.exit + 0x100
    retain_ref = Sample.exit + 0x110
    delete_ref = Sample.exit + 0x120
    host_time = Sample.exit + 0x130
    guarded_call = Sample.exit + 0x140
    filetime_epoch = 116444736000000000
    reference_offset = 0x4000

    def __init__(self, image, native):
        super().__init__(image)
        self.cpu.mem_map(self.queue_heap, 0x20000)
        self.next_alloc = self.queue_heap
        self.allocations = {}
        self.references = {}
        self.calls = []
        self.locked = set()
        self.now_micros = 0
        self.native_result = 37
        self.fail_retain = False
        self.native = native
        self.native_commands = []
        self.native_events = []

        self.put("Q", 0x49ec08, self.context + 0x300)
        self.put("Q", self.context + 0x318, self.native_write)
        self.put("3Q", 0x49ec10, self.guard, self.writes, 0)
        self.put("B", self.guard + 0x14, 1)
        self.put("Q", self.env, self.vtable)
        self.put("Q", self.other_env, self.vtable)
        self.put("2Q", self.vtable + 0xa8, self.retain_ref, self.delete_ref)

        # The image vtable stores absolute addresses from the captured process.
        vtable = self.get("5Q", 0x4664a0)
        image_base = vtable[3] - 0x423930
        offsets = tuple(address - image_base for address in vtable)
        assert offsets == (0x38040, 0x38050, 0x38080, 0x423930, 0x380c0)
        self.put("5Q", 0x4664a0, *offsets)
        self.put("Q", 0x4a5da0, self.host_time)
        self.put("Q", 0x48cd48, self.guarded_call)
        self.cpu.mem_write(self.guarded_call, b"\xff\xe0")  # jmp rax

        for address, callback in (
            (self.native_write, self.write),
            (self.retain_ref, self.retain),
            (self.delete_ref, self.delete),
            (self.host_time, self.clock),
            (0x30cc0, self.query),
            (0x42ba20, self.lock),
            (0x42ba70, self.unlock),
            (0x42b890, lambda *_: None),
            (0x4643a0, self.allocate),
            (0x464370, self.free),
            (0x4643c0, self.copy),
            (0x4643d0, self.move),
            (0x4643e0, self.wipe),
        ):
            self.stub(address, callback)

    def stub(self, address, callback):
        # Keep the raw time conversion and allocation wrappers installed in the capture.
        if address not in (0x422600, 0x4228c0):
            super().stub(address, callback)

    def read_bytes(self, address, length):
        return bytes(self.cpu.mem_read(address, length)) if length else b""

    def lock(self, *_):
        target = self.reg(UC_X86_REG_RCX)
        assert target in (self.guard, self.writes) and target not in self.locked
        self.locked.add(target)
        if target == self.writes:
            self.calls.append(("lock",))

    def unlock(self, *_):
        target = self.reg(UC_X86_REG_RCX)
        self.locked.remove(target)
        if target == self.writes:
            self.calls.append(("unlock",))

    def clock(self, *_):
        self.calls.append(("clock", self.now_micros))
        self.put("Q", self.reg(UC_X86_REG_RCX), self.filetime_epoch + 10 * self.now_micros)

    def query(self, *_):
        self.calls.append(("query", self.reg(UC_X86_REG_RCX)))
        self.put("i", self.reg(UC_X86_REG_RDX), self.delay)
        self.set(UC_X86_REG_RAX, self.selection)

    def allocate(self, *_):
        assert self.writes in self.locked
        size = self.reg(UC_X86_REG_RCX)
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert 0 < size <= 0x1000 and self.next_alloc <= self.queue_heap + 0x20000
        self.allocations[address] = size
        self.cpu.mem_write(address, bytes(size))
        self.calls.append(("alloc", address, size))
        self.set(UC_X86_REG_RAX, address)

    def free(self, *_):
        assert self.writes in self.locked
        address = self.reg(UC_X86_REG_RCX)
        self.calls.append(("free", address, self.allocations.pop(address)))

    def transfer(self, name):
        target, source, length = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        payload = self.read_bytes(source, length)
        if length:
            self.cpu.mem_write(target, payload)
        self.calls.append((name, target, source, payload))
        self.set(UC_X86_REG_RAX, target)

    def copy(self, *_):
        self.transfer("copy")

    def move(self, *_):
        self.transfer("move")

    def wipe(self, *_):
        target, value, length = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        assert target in self.allocations and value == 0 and length <= self.allocations[target]
        self.calls.append(("wipe", target, self.read_bytes(target, length)))
        if length:
            self.cpu.mem_write(target, bytes(length))
        self.set(UC_X86_REG_RAX, target)

    def retain(self, *_):
        assert self.writes in self.locked
        env, fd = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX))
        assert env in (self.env, self.other_env)
        global_fd = fd + self.reference_offset if fd and not self.fail_retain else 0
        if global_fd:
            self.references[global_fd] = self.references.get(global_fd, 0) + 1
        self.calls.append(("retain", env, fd, global_fd))
        self.set(UC_X86_REG_RAX, global_fd)

    def delete(self, *_):
        assert self.writes in self.locked
        env, global_fd = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX))
        assert env in (self.env, self.other_env) and self.references[global_fd] > 0
        self.references[global_fd] -= 1
        if self.references[global_fd] == 0:
            del self.references[global_fd]
        self.calls.append(("delete", env, global_fd))

    def write(self, *_):
        length, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x28)
        env, class_arg, fd, buffer = (
            self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        )
        if self.writes in self.locked:
            assert buffer in self.allocations and (not fd or fd in self.references)
        else:
            assert buffer == self.buffer
        self.calls.append(("write", env, class_arg, fd, self.read_bytes(buffer, length)))
        self.set(UC_X86_REG_RAX, self.native_result & 0xffffffff)

    def run(self, address, *register_args):
        self.put("Q", self.stack, self.exit)
        for register, value in zip(
            (UC_X86_REG_RSP, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9),
            (self.stack, *register_args),
            strict=True,
        ):
            self.set(register, value)
        self.cpu.emu_start(address, self.exit, count=100000)
        assert self.reg(UC_X86_REG_RIP) == self.exit and not self.locked

    def dispatch(self, selection, delay, payload, *, fd=None, env=None, class_arg=None):
        fd = self.fd if fd is None else fd
        env = self.env if env is None else env
        class_arg = self.class_arg if class_arg is None else class_arg
        start = len(self.calls)
        if self.native:
            guard, queue = self.get("2Q", 0x49ec10)
            flush, = self.get("B", self.writes + 0x38)
            self.native_commands.append(("W", env, class_arg, self.now_micros, selection, delay, fd,
                                         int(bool(guard and queue)), flush, int(self.fail_retain),
                                         self.native_result, payload.hex() or "-"))
        self.selection = selection
        self.delay = delay
        self.put("i", self.stack + 0x28, len(payload))
        self.cpu.mem_write(self.buffer, payload + b"\xc4" * 16)
        self.run(0x35d80, env, class_arg, fd, self.buffer)
        result = self.reg(UC_X86_REG_RAX)
        result = result if result < 0x80000000 else result - 0x100000000
        if self.native:
            self.record_native_events(start)
            self.native_events.append(("result", result))
        return result

    def flush(self, *, env=None, class_arg=None):
        env = self.env if env is None else env
        class_arg = self.class_arg if class_arg is None else class_arg
        start = len(self.calls)
        self.run(0x36130, self.writes, env, class_arg, self.native_write)
        if self.native:
            self.native_commands.append(("F", env, class_arg, self.native_result))
            self.record_native_events(start)

    def record_native_events(self, start):
        for call in self.calls[start:]:
            if call[0] == "write":
                self.native_events.append((*call[:-1], call[-1].hex() or "-"))
            elif call[0] in ("query", "clock", "retain", "delete"):
                self.native_events.append(call)

    def compare_native(self):
        if not self.native:
            return
        def rows(events):
            return [" ".join(map(str, row)) for row in events]

        process = subprocess.run([str(self.native.resolve())], input="\n".join(rows(self.native_commands)) + "\n",
                                 text=True, capture_output=True, check=True)
        actual = process.stdout.splitlines()
        expected = rows(self.native_events)
        assert len(actual) == len(expected), (len(actual), len(expected))
        for index, (observed, wanted) in enumerate(zip(actual, expected, strict=True)):
            assert observed == wanted, (index, observed, wanted)

    def records(self):
        blocks, = self.get("Q", self.writes + 0x10)
        first, count = self.get("2Q", self.writes + 0x28)
        for index in range(first, first + count):
            block, = self.get("Q", blocks + 8 * (index >> 8))
            record, owner = self.get("2Q", block + 16 * (index & 0xff))
            assert record == owner + 0x10 and self.allocations[owner] == 0x30
            assert self.get("2Q", owner) == (0x4664a0, 0)
            fd, buffer, length, deadline = self.get("2Qi4xq", record)
            assert self.allocations[buffer] == max(length, 1)
            yield owner, buffer, fd, self.read_bytes(buffer, length), deadline

    def pending(self):
        return [(fd, payload, deadline) for _, _, fd, payload, deadline in self.records()]


def cases():
    write = ("write", 64)
    due = ("write", 31)
    queue = ("queue", 64, 7)
    query = ("free", "query")
    forward = ("flush-all", write)
    return (
        Case("no write guard", (write,), guard=False, expected_release=2),
        Case("no delay queue", (write,), queue=False, expected_release=2),
        Case("description mismatch", ("free", write), description="miss", expected_release=2),
        Case("flush requested", ("free", *forward), flush=True, expected_release=2),
        Case("release on matched thread", (*query, *forward)),
        Case("description function unavailable", ("query", *forward), description="unavailable"),
        Case("description retrieval failed", ("query", *forward), description="error"),
        Case("empty description", (*query, *forward), description=""),
        Case("input permission absent", (*query, *forward), permission=False, expected_release=2),
        Case("delay without active trail", (*query, due, queue), remaining=0, expected_release=0, earlier_write=True),
        Case("active hold keeps earlier writes queued", (*query, queue), remaining=0, active=True,
             expected_release=0, earlier_write=True),
        Case("negative delay is sign-extended", (*query, ("queue", 64, -7)), remaining=0, delay=-7,
             expected_release=0),
        Case("remaining release forces forwarding", (*query, due, *forward), earlier_write=True),
        Case("later module adds delay", (*query, ("queue", 64, 16)), remaining=0, active=True,
             other_mode=2, expected_release=0),
        Case("later module overrides hold", (*query, *forward), remaining=0, active=True,
             other_remaining=1, other_mode=2, expected_release=0),
        Case("invalid context", ("free", *forward), valid_context=False, expected_release=2),
        Case("trail disabled", (*query, *forward), enabled=False, expected_release=2),
        Case("alternate segment closed", (*query, due, queue), remaining=0, active=True, alternate=True,
             expected_release=0, earlier_write=True),
    )


def enqueue_calls(sample, record, fd, env):
    owner, buffer, global_fd, payload, _ = record
    return [
        ("alloc", owner, 0x30),
        ("retain", env, fd, global_fd),
        ("alloc", buffer, max(len(payload), 1)),
        ("copy", buffer, sample.buffer, payload),
    ]


def release_calls(record, env, class_arg):
    owner, buffer, fd, payload, _ = record
    calls = [("write", env, class_arg, fd, payload)]
    if fd:
        calls.append(("delete", env, fd))
    return [
        *calls,
        ("wipe", buffer, payload),
        ("free", buffer, max(len(payload), 1)),
        ("free", owner, 0x30),
    ]


def check_due_queue(image, native):
    sample = RawWriteSample(image, native)
    global_fd = sample.fd + sample.reference_offset
    sample.now_micros = 100999
    assert sample.dispatch(1, 7, b"alpha") == 5
    assert sample.pending() == [(global_fd, b"alpha", 107)]
    first, = sample.records()
    map_address, = sample.get("Q", sample.writes + 8)
    block, = sample.get("Q", map_address)
    assert sample.calls == [
        ("query", 5), ("clock", 100999), ("lock",),
        *enqueue_calls(sample, first, sample.fd, sample.env),
        ("alloc", map_address, 8), ("alloc", block, 0x1000), ("unlock",),
    ]
    sample.cpu.mem_write(sample.buffer, b"reused")
    assert sample.pending() == [(global_fd, b"alpha", 107)]

    sample.calls.clear()
    sample.now_micros = 104100
    assert sample.dispatch(0, 1, b"bravo", fd=sample.fd + 1) == 5
    assert sample.pending() == [(global_fd, b"alpha", 107), (global_fd + 1, b"bravo", 105)]
    _, second = sample.records()
    assert sample.calls == [
        ("query", 5), ("lock",), ("clock", 104100), ("unlock",),
        ("clock", 104100), ("lock",), *enqueue_calls(sample, second, sample.fd + 1, sample.env), ("unlock",),
    ]

    sample.calls.clear()
    sample.now_micros = 106999
    assert sample.dispatch(0, 9, b"charlie") == 7
    assert sample.pending() == [
        (global_fd, b"alpha", 107), (global_fd + 1, b"bravo", 105), (global_fd, b"charlie", 115),
    ]
    _, _, third = sample.records()
    assert sample.calls == [
        ("query", 7), ("lock",), ("clock", 106999), ("unlock",),
        ("clock", 106999), ("lock",), *enqueue_calls(sample, third, sample.fd, sample.env), ("unlock",),
    ]

    sample.calls.clear()
    sample.now_micros = 107000
    sample.native_result = -23
    assert sample.dispatch(0, 3, b"delta", env=sample.other_env, class_arg=sample.other_class) == 5
    assert sample.pending() == [(global_fd, b"charlie", 115), (global_fd, b"delta", 110)]
    _, fourth = sample.records()
    assert sample.calls == [
        ("query", 5), ("lock",),
        ("clock", 107000), *release_calls(first, sample.other_env, sample.other_class),
        ("clock", 107000), *release_calls(second, sample.other_env, sample.other_class),
        ("clock", 107000), ("unlock",),
        ("clock", 107000), ("lock",), *enqueue_calls(sample, fourth, sample.fd, sample.other_env), ("unlock",),
    ]
    assert sample.references == {global_fd: 2}

    sample.calls.clear()
    sample.flush()
    assert sample.calls == [
        ("lock",), *release_calls(third, sample.env, sample.class_arg),
        *release_calls(fourth, sample.env, sample.class_arg), ("unlock",),
    ]
    assert not sample.pending() and not sample.references
    assert sample.allocations == {map_address: 8, block: 0x1000}
    sample.compare_native()


def check_nonpositive_deadlines(image, native):
    sample = RawWriteSample(image, native)
    sample.now_micros = -1999
    global_fd = sample.fd + sample.reference_offset
    expected = [(b"zero delay", -1), (b"negative delay", -1), (b"zero deadline", 0), (b"positive deadline", 1)]
    for delay, (payload, deadline) in zip((0, -7, 1, 2), expected, strict=True):
        sample.calls.clear()
        assert sample.dispatch(1, delay, payload) == len(payload)
        assert sample.pending()[-1] == (global_fd, payload, deadline)
        clocks = [call for call in sample.calls if call[0] == "clock"]
        assert clocks == ([("clock", -1999)] if delay > 0 else [])

    first, second, third, fourth = sample.records()
    sample.calls.clear()
    sample.now_micros = 0
    sample.native_result = -23
    assert sample.dispatch(2, 0, b"forwarded") == -23
    assert sample.calls == [
        ("query", 9), ("lock",),
        *release_calls(first, sample.env, sample.class_arg),
        *release_calls(second, sample.env, sample.class_arg),
        *release_calls(third, sample.env, sample.class_arg),
        ("clock", 0), ("unlock",), ("lock",),
        *release_calls(fourth, sample.env, sample.class_arg),
        ("unlock",), ("write", sample.env, sample.class_arg, sample.fd, b"forwarded"),
    ]
    assert not sample.pending() and not sample.references
    sample.compare_native()


def check_requested_flush(image, native):
    sample = RawWriteSample(image, native)
    sample.fail_retain = True
    assert sample.dispatch(1, -1, b"") == 0
    assert sample.pending() == [(0, b"", -1)]
    record, = sample.records()
    assert sample.calls[2:6] == enqueue_calls(sample, record, sample.fd, sample.env)

    sample.calls.clear()
    sample.put("B", sample.writes + 0x38, 1)
    sample.put("Q", 0x49ec10, 0)
    assert sample.dispatch(1, 999, b"unrouted") == sample.native_result
    assert sample.calls == [("write", sample.env, sample.class_arg, sample.fd, b"unrouted")]
    assert sample.pending() == [(0, b"", -1)]
    assert sample.get("B", sample.writes + 0x38) == (1,)
    sample.put("Q", 0x49ec10, sample.guard)
    sample.calls.clear()
    assert sample.dispatch(1, 999, b"write-through") == sample.native_result
    assert sample.calls == [
        ("lock",), *release_calls(record, sample.env, sample.class_arg),
        ("unlock",), ("write", sample.env, sample.class_arg, sample.fd, b"write-through"),
    ]
    assert not sample.pending() and not sample.references
    assert sample.get("B", sample.writes + 0x38) == (0,)
    sample.compare_native()


def check_block_boundary(image, native):
    sample = RawWriteSample(image, native)
    for index in range(513):
        assert sample.dispatch(1, 0, index.to_bytes(2, "little"), fd=sample.fd + index) == 2
    records = list(sample.records())
    assert sample.pending() == [
        (sample.fd + sample.reference_offset + index, index.to_bytes(2, "little"), -1)
        for index in range(513)
    ]
    map_address, block_slot = sample.get("2Q", sample.writes + 8)
    blocks = sample.get("3Q", block_slot)
    sample.calls.clear()
    sample.flush()
    expected = [("lock",)]
    for index, record in enumerate(records):
        expected.extend(release_calls(record, sample.env, sample.class_arg))
        if index == 511:
            expected.append(("free", blocks[0], 0x1000))
    assert sample.calls == [*expected, ("unlock",)]
    assert not sample.pending() and not sample.references
    assert sample.get("2Q", sample.writes + 0x28) == (257, 0)
    assert sample.allocations == {map_address: 32, blocks[1]: 0x1000, blocks[2]: 0x1000}
    sample.compare_native()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    scenarios = cases()
    queue_checks = (check_due_queue, check_nonpositive_deadlines, check_requested_flush, check_block_boundary)
    for image in args.images:
        contents = image.read_bytes()
        sample = WriteSample(contents)
        for case in scenarios:
            sample.replay(case)
        print(f"{image.parent.name}: {len(scenarios)} outgoing native-write scenarios passed")
        for check in queue_checks:
            check(contents, args.native)
        qualifier = " and native differential" if args.native else ""
        print(f"{image.parent.name}: {len(queue_checks)} raw queue{qualifier} scenarios passed")


if __name__ == "__main__":
    main()
