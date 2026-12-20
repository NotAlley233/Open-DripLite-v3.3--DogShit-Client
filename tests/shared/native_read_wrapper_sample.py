"""Replay the raw incoming JNI wrapper with synthetic JNI and Windows calls."""

import argparse
import struct
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import subprocess

from unicorn import (
    UC_ARCH_X86, UC_ERR_READ_UNMAPPED, UC_HOOK_CODE, UC_HOOK_MEM_READ,
    UC_HOOK_MEM_READ_UNMAPPED, UC_HOOK_MEM_WRITE, UC_MODE_64, Uc, UcError,
)
from unicorn.x86_const import (
    UC_X86_REG_GS_BASE, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


FIONBIO = 0x8004667E
DESCRIPTOR_VTABLE = 0x4663E0
DESCRIPTOR_VTABLE_FIRST_METHOD = 0x4238A0
READ_WRAPPER = 0x35980
READ_QUERY = 0x30C20
READ_TEARDOWN = 0x37F30


def signed_int(value):
    value &= 0xFFFFFFFF
    return value - (1 << 32) if value & (1 << 31) else value


@dataclass(frozen=True)
class Inputs:
    description: str | None = "recv io"
    description_available: bool = True
    description_status: int = 0
    guard: bool = True
    wait: bool = False
    context: bool = True
    context_valid: bool = True
    permission: bool = True
    enabled11: bool = False
    active11: bool = False
    enabled16: bool = True
    active16: bool = True
    mode16: int = 4
    receive16: bool = False
    phase_skip16: int = 0
    alternate16: bool = False
    alternate_open16: bool = False
    fd: bool = True
    field: str = "cached"
    known_socket: bool = False
    ioctl: bool = True
    ioctl_status: int = 0
    ioctl_output: int = 0
    drop_ioctl: bool = False
    forwarded_result: int = -19


@dataclass(frozen=True)
class ReplayResult:
    result: int
    events: tuple
    sockets: tuple[int, ...]


class ReadSample(Sample):
    guard = Sample.base + 0x12000
    module11 = Sample.base + 0x15000
    module16 = Sample.base + 0x16000
    env = Sample.base + 0x17000
    description = Sample.base + 0x18000
    descriptor = Sample.base + 0x19000
    descriptor_class = Sample.base + 0x19010
    field_id = Sample.base + 0x19020
    original_holder = Sample.base + 0x1A000
    sockets = Sample.base + 0x1A800
    socket_filter = Sample.base + 0x1B000
    query_filter = Sample.base + 0x1B080
    permission = Sample.base + 0x1C000
    buffer = Sample.base + 0x1E123
    current_thread = Sample.exit + 0x100
    describe_thread = Sample.exit + 0x110
    free_description = Sample.exit + 0x120
    ioctl = Sample.exit + 0x130
    original = Sample.exit + 0x140
    get_object_class = Sample.exit + 0x150
    get_field_id = Sample.exit + 0x160
    delete_local_ref = Sample.exit + 0x170
    get_int_field = Sample.exit + 0x180
    indirect_tail = Sample.exit + 0x190
    restore_ioctl = Sample.exit + 0x1A0
    fd = -17
    length = -623

    def __init__(self, image):
        super().__init__(image)

        # The emulator maps the capture at RVA zero. Fix those five pointers
        # so the actual description owner's two destruction steps can execute.
        image_base = self.get("Q", DESCRIPTOR_VTABLE)[0] - DESCRIPTOR_VTABLE_FIRST_METHOD
        for slot in range(DESCRIPTOR_VTABLE, DESCRIPTOR_VTABLE + 40, 8):
            self.put("Q", slot, self.get("Q", slot)[0] - image_base)
        self.put("Q", 0x48CD48, self.indirect_tail)
        self.cpu.mem_write(self.indirect_tail, b"\xff\xe0")  # jmp rax

        self.put("Q", 0x465678, self.permission)
        self.put("2Q", 0x49EC98, self.objects, self.objects + 16)
        self.put("2Q", self.objects, self.module11, self.module16)
        for ordinal, module, callback in ((11, self.module11, 0x5F980), (16, self.module16, 0x7F2A0)):
            self.put("Q", module, module + 0x100)
            self.put("Q", module + 0x110, 0x49070)
            self.put("Q", module + 0x1A8, callback)
            self.observe(callback, ("module", ordinal))
        self.observe(READ_QUERY, "query")

        self.put("Q", self.env, self.env + 0x100)
        for offset, address in ((0xF8, self.get_object_class), (0x2F0, self.get_field_id),
                                (0xB8, self.delete_local_ref), (0x320, self.get_int_field)):
            self.put("Q", self.env + 0x100 + offset, address)

        self.put("Q", 0x49EBF0, self.original_holder)
        self.put("Q", self.original_holder + 0x18, self.original)
        self.put("Q", 0x48D7C8, self.current_thread)
        self.put("Q", 0x48D888, self.free_description)
        self.put("Q", 0x49EC00, self.socket_filter)
        self.put("Q", 0x49EC28, self.query_filter)
        self.cpu.mem_write(self.socket_filter, "io\0".encode("utf-16-le"))
        self.cpu.mem_write(self.query_filter, "recv\0".encode("utf-16-le"))
        for address, callback in (
            (self.current_thread, self.host_current_thread),
            (self.describe_thread, self.host_describe_thread),
            (self.free_description, self.host_free_description),
            (self.ioctl, self.host_ioctl),
            (self.original, self.host_read),
            (self.get_object_class, self.host_get_object_class),
            (self.get_field_id, self.host_get_field_id),
            (self.delete_local_ref, self.host_delete_local_ref),
            (self.get_int_field, self.host_get_int_field),
            (0x42BA20, self.guard_lock), (0x42BA70, self.guard_unlock),
            (0x42B890, self.guard_notify), (0x42B8B0, self.guard_wait),
            (0x4226E0, self.free_allocation), (0x464460, self.wcsstr),
            (0x4643C0, self.copy_directory),
            (self.restore_ioctl, self.host_restore_ioctl),
            (0x3C8891, self.free_query_filter), (0x41FC88, self.free_socket_filter),
        ):
            self.stub(address, callback)

    def observe(self, address, event):
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.events.append(event), begin=address, end=address)

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        assert size in (16, 24), size
        address = self.next_alloc
        self.next_alloc += 32
        self.cpu.mem_write(address, bytes(size))
        self.allocations[address] = size
        self.set(UC_X86_REG_RAX, address)

    def free_allocation(self, *_):
        self.events.append(("free", self.allocations.pop(self.reg(UC_X86_REG_RCX))))

    def copy_directory(self, *_):
        dest, source, size = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        assert source == self.objects and size == 16
        self.cpu.mem_write(dest, bytes(self.cpu.mem_read(source, size)))

    def guard_lock(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.guard
        self.events.append("lock")

    def guard_unlock(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.guard
        self.events.append("unlock")

    def guard_notify(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.guard + 8
        self.events.append("notify")

    def guard_wait(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.guard + 8
        assert self.get("Q", self.reg(UC_X86_REG_RDX)) == (self.guard,)
        self.events.append("wait")
        self.put("B", self.guard + 0x14, 1)

    def host_current_thread(self, *_):
        self.events.append("current-thread")
        self.set(UC_X86_REG_RAX, 172)

    def host_describe_thread(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 172
        self.events.append("describe")
        description = 0 if self.inputs.description is None else self.description
        self.put("Q", self.reg(UC_X86_REG_RDX), description)
        self.set(UC_X86_REG_RAX, self.inputs.description_status & 0xFFFFFFFF)

    def host_free_description(self, *_):
        address = 0 if self.inputs.description is None else self.description
        assert self.reg(UC_X86_REG_RCX) == address
        self.events.append(("local-free", bool(address)))

    def wcsstr(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.description
        pattern = self.reg(UC_X86_REG_RDX)
        assert pattern in (self.socket_filter, self.query_filter)
        needle = "io" if pattern == self.socket_filter else "recv"
        self.events.append(("wcsstr", needle))
        index = self.inputs.description.find(needle)
        self.set(UC_X86_REG_RAX, self.description + index * 2 if index >= 0 else 0)

    def host_get_object_class(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.env and self.reg(UC_X86_REG_RDX) == self.descriptor
        self.events.append("get-class")
        self.set(UC_X86_REG_RAX, 0 if self.inputs.field == "class-failed" else self.descriptor_class)

    def host_get_field_id(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.env and self.reg(UC_X86_REG_RDX) == self.descriptor_class
        assert bytes(self.cpu.mem_read(self.reg(UC_X86_REG_R8), 3)) == b"fd\0"
        assert bytes(self.cpu.mem_read(self.reg(UC_X86_REG_R9), 2)) == b"I\0"
        self.events.append("get-field-id")
        self.set(UC_X86_REG_RAX, 0 if self.inputs.field == "id-failed" else self.field_id)

    def host_delete_local_ref(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.env and self.reg(UC_X86_REG_RDX) == self.descriptor_class
        self.events.append("delete-local")

    def host_get_int_field(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.env and self.reg(UC_X86_REG_RDX) == self.descriptor
        assert self.reg(UC_X86_REG_R8) == self.field_id
        self.events.append(("read-fd", self.fd))
        self.set(UC_X86_REG_RAX, self.fd & 0xFFFFFFFF)

    def host_ioctl(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.fd & 0xFFFFFFFFFFFFFFFF
        assert self.reg(UC_X86_REG_RDX) == FIONBIO
        pointer = self.reg(UC_X86_REG_R8)
        mode, = self.get("I", pointer)
        if mode == 0:
            status, output = self.inputs.ioctl_status, self.inputs.ioctl_output
            if self.inputs.drop_ioctl:
                self.put("Q", 0x49EC30, 0)
        else:
            assert mode == 1 and self.get("q", self.sockets) == (self.fd,)
            status, output = -1, mode
        self.events.append(("ioctl", self.fd, mode, status, output))
        self.put("I", pointer, output)
        self.set(UC_X86_REG_RAX, status & 0xFFFFFFFF)

    def host_read(self, *_):
        assert self.get("i", self.guard + 0x10) == (int(self.inputs.guard),)
        args = tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        assert args == (self.env, self.descriptor_class, self.descriptor if self.inputs.fd else 0, self.buffer)
        assert self.get("i", self.reg(UC_X86_REG_RSP) + 0x28) == (self.length,)
        self.events.append(("original", self.inputs.forwarded_result))
        self.set(UC_X86_REG_RAX, self.inputs.forwarded_result & 0xFFFFFFFF)

    def host_restore_ioctl(self, *_):
        socket = self.reg(UC_X86_REG_RCX)
        assert self.reg(UC_X86_REG_RDX) == FIONBIO
        pointer = self.reg(UC_X86_REG_R8)
        assert self.get("I", pointer) == (0,)
        self.events.append(("restore", socket if socket < (1 << 63) else socket - (1 << 64)))
        self.put("I", pointer, 257)
        self.set(UC_X86_REG_RAX, 0xFFFFFFFF)

    def free_query_filter(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.query_filter
        self.events.append("free-query-filter")

    def free_socket_filter(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.socket_filter
        self.events.append("free-socket-filter")

    def teardown(self, sockets, ioctl):
        self.events = []
        target = self.restore_ioctl if ioctl else 0
        capacity = self.sockets + 32
        self.put("3Q", 0x49EBD0, self.sockets, self.sockets + len(sockets) * 8, capacity)
        for index, socket in enumerate(sockets):
            self.put("q", self.sockets + index * 8, socket)
        self.put("Q", 0x49EBE8, self.field_id)
        self.put("Q", 0x49EC20, self.describe_thread)
        self.put("Q", 0x49EC28, self.query_filter)
        self.put("Q", 0x49EC00, self.socket_filter)
        self.put("Q", 0x49EC30, target)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(READ_TEARDOWN, self.exit, count=500)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.get("3Q", 0x49EBD0) == (self.sockets, self.sockets, capacity)
        assert all(self.get("Q", slot) == (0,) for slot in (0x49EBE8, 0x49EC00, 0x49EC20, 0x49EC28))
        assert self.get("Q", 0x49EC30) == (target,)
        expected = tuple(("restore", socket) for socket in sockets) if ioctl else ()
        assert tuple(self.events) == expected + ("free-query-filter", "free-socket-filter")
        return self.events

    def replay(self, inputs):
        self.inputs, self.events, self.allocations = inputs, [], {}
        self.next_alloc = self.heap
        self.put("Q", 0x49EBF8, self.guard if inputs.guard else 0)
        self.put("B", self.guard + 0x14, not inputs.wait)
        self.put("Q", 0x49EC20, self.describe_thread if inputs.description_available else 0)
        self.put("Q", 0x49EC30, self.ioctl if inputs.ioctl else 0)
        self.put("Q", 0x49EBE8, self.field_id if inputs.field == "cached" else 0)
        self.put("3Q", 0x49EBD0, self.sockets, self.sockets + 8 * inputs.known_socket, self.sockets + 32)
        self.put("q", self.sockets, self.fd if inputs.known_socket else 0)
        self.put("Q", 0x49EAD8, self.context if inputs.context else 0)
        self.put("I", self.context + 0x20, 0x2C981288 if inputs.context_valid else 0)
        self.put("B", self.permission, inputs.permission)
        self.put("B", self.module11 + 0x84, inputs.enabled11)
        self.put("B", self.module11 + 0xA90, inputs.active11)
        self.put("B", self.module16 + 0x84, inputs.enabled16)
        self.put("B", self.module16 + 0xAF5, inputs.active16)
        self.put("i", self.module16 + 0xAE8, inputs.phase_skip16)
        self.put("i", self.module16 + 0xAF8, 73)
        self.put("B", self.module16 + 0xAFC, inputs.alternate_open16)
        self.put("i", self.config + 0x1C4, inputs.mode16)
        self.put("B", self.config + 0x1CB, inputs.alternate16)
        self.put("B", self.config + 0x1CC, inputs.receive16)
        self.cpu.mem_write(self.description, (inputs.description or "").encode("utf-16-le").ljust(48, b"\0"))
        self.put("Q", self.stack, self.exit)
        self.put("i", self.stack + 0x28, self.length)
        for register, value in (
            (UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.env), (UC_X86_REG_RDX, self.descriptor_class),
            (UC_X86_REG_R8, self.descriptor if inputs.fd else 0), (UC_X86_REG_R9, self.buffer),
        ):
            self.set(register, value)
        self.cpu.emu_start(READ_WRAPPER, self.exit, count=4000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.get("i", self.guard + 0x10) == (0,)
        assert self.get("i", self.module16 + 0xAF8) == (73,)
        assert not self.allocations
        end, = self.get("Q", 0x49EBD8)
        sockets = tuple(self.get("q", address)[0] for address in range(self.sockets, end, 8))
        return ReplayResult(signed_int(self.reg(UC_X86_REG_RAX)), tuple(self.events), sockets)


@dataclass(frozen=True)
class Case:
    name: str
    inputs: Inputs
    suppressed: bool = True
    modules: tuple = (16,)
    ioctls: tuple = (0, 1)
    socket_recorded: bool = True
    required: tuple = ()
    absent: tuple = ()

    def check(self, replay):
        events = replay.events
        assert replay.result == (0 if self.suppressed else self.inputs.forwarded_result)
        assert replay.sockets == ((ReadSample.fd,) if self.socket_recorded else ())
        assert tuple(event[1] for event in events if isinstance(event, tuple) and event[0] == "module") == self.modules
        assert tuple(event[2] for event in events if isinstance(event, tuple) and event[0] == "ioctl") == self.ioctls
        assert (("original", self.inputs.forwarded_result) in events) == (not self.suppressed)
        assert all(event in events for event in self.required)
        assert all(event not in events for event in self.absent)
        if self.inputs.guard:
            entry = ("lock", "wait", "unlock", "notify") if self.inputs.wait else ("lock", "unlock", "notify")
            exit = ("lock", "unlock", "notify")
            if self.inputs.description_available and self.inputs.description_status >= 0:
                exit += (("local-free", self.inputs.description is not None), ("free", 24))
            assert events[:len(entry)] == entry and events[-len(exit):] == exit


def cases():
    base = Inputs()
    no_socket = {"ioctls": (), "socket_recorded": False}
    forward = {"suppressed": False, "modules": ()}
    yield Case("baseline", base)
    yield Case("guard absent", replace(base, guard=False), **forward, **no_socket, absent=("lock", "describe", "query"))
    yield Case("guard closed", replace(base, wait=True), required=("wait",))
    yield Case("description API absent", replace(base, description_available=False), **no_socket, absent=("describe",))
    yield Case("description failed", replace(base, description_status=-1), **no_socket, absent=(("local-free", True),))
    yield Case("description succeeded with null", replace(base, description=None), **no_socket, absent=(("wcsstr", "recv"),))
    yield Case("description succeeded with empty", replace(base, description=""), **forward, **no_socket,
               required=(("wcsstr", "io"),), absent=("query", ("wcsstr", "recv")))
    yield Case("positive description status", replace(base, description_status=1))
    yield Case("shared filter only", replace(base, description="recv"), **no_socket)
    yield Case("socket filter only", replace(base, description="io"), **forward, absent=("query",))
    yield Case("case matters", replace(base, description="RECV IO"), **forward, **no_socket, absent=("query",))
    yield Case("null JNI descriptor", replace(base, fd=False), **no_socket, absent=(("wcsstr", "io"),))
    yield Case("JNI descriptor class missing", replace(base, field="class-failed"), **no_socket,
               required=("get-class",), absent=("get-field-id", "delete-local", ("read-fd", ReadSample.fd)))
    yield Case("JNI fd field missing", replace(base, field="id-failed"), **no_socket,
               required=("get-field-id", "delete-local"), absent=(("read-fd", ReadSample.fd),))
    yield Case("JNI fd field cache fill", replace(base, field="learn"), required=("get-field-id", "delete-local"))
    yield Case("known socket", replace(base, known_socket=True), ioctls=(), required=(("read-fd", ReadSample.fd),))
    yield Case("ioctl unavailable", replace(base, ioctl=False), **no_socket)
    yield Case("first ioctl failed", replace(base, ioctl_status=-1), ioctls=(0,), socket_recorded=False)
    yield Case("first ioctl output nonzero", replace(base, ioctl_output=1), ioctls=(0,), socket_recorded=False)
    yield Case("other negative ioctl status", replace(base, ioctl_status=-2))
    yield Case("ioctl removed after first call", replace(base, drop_ioctl=True), ioctls=(0,))
    yield Case("query context missing", replace(base, context=False), **forward, required=("query",), absent=(("free", 16),))
    yield Case("query context status mismatch", replace(base, context_valid=False), **forward,
               required=("query",), absent=(("free", 16),))
    yield Case("module 11 short circuits 16", replace(base, enabled11=True, active11=True), modules=(11,))
    yield Case("module 11 false proceeds to 16", replace(base, enabled11=True), modules=(11, 16))
    yield Case("module 11 disabled", replace(base, active11=True))
    yield Case("input permission denied", replace(base, permission=False, enabled11=True, active11=True),
               suppressed=False, modules=(11, 16))
    yield Case("module 16 disabled", replace(base, enabled16=False), **forward)
    yield Case("module 16 inactive", replace(base, active16=False), suppressed=False)
    yield Case("module 16 phase skip positive", replace(base, phase_skip16=1), suppressed=False)
    yield Case("module 16 phase skip negative", replace(base, phase_skip16=-1))
    yield Case("module 16 receive option absent", replace(base, mode16=1), suppressed=False)
    yield Case("module 16 receive option enabled", replace(base, mode16=1, receive16=True))
    yield Case("module 16 alternate closed", replace(base, alternate16=True), suppressed=False)
    yield Case("module 16 alternate open", replace(base, alternate16=True, alternate_open16=True))
    yield Case("positive host return", replace(base, guard=False, forwarded_result=2147483647), **forward, **no_socket)


def quoted(value):
    return '"' + value.replace('\\', '\\\\').replace('"', '\\"') + '"'


def native_input(inputs):
    describes_thread = inputs.description_available and inputs.description_status >= 0 and inputs.description is not None
    gate_holds = inputs.permission and inputs.active11
    trail_holds = (
        inputs.permission and (inputs.mode16 == 4 or inputs.receive16) and inputs.phase_skip16 <= 0
        and inputs.active16 and (not inputs.alternate16 or inputs.alternate_open16)
    )
    words = (
        int(inputs.guard), int(inputs.context and inputs.context_valid), int(describes_thread),
        quoted(inputs.description or ""), quoted("recv"), quoted("io"),
        int(inputs.fd), int(inputs.field in ("cached", "learn")), ReadSample.fd,
        int(inputs.ioctl), inputs.ioctl_status, inputs.ioctl_output, int(not inputs.drop_ioctl),
        int(inputs.enabled11), int(gate_holds), int(inputs.enabled16), int(trail_holds), inputs.forwarded_result,
    )
    commands = ["n"]
    if inputs.known_socket:
        commands.append(f"k {ReadSample.fd}")
    commands.append("d " + " ".join(map(str, words)))
    return "\n".join(commands) + "\n"


def native_output(result):
    lines = []
    for event in result.events:
        if not isinstance(event, tuple):
            continue
        if event[0] == "read-fd":
            lines.append(f"fd {event[1]}")
        elif event[0] == "ioctl":
            lines.append(f"socket {event[1]} {event[2]}")
        elif event[0] == "module":
            lines.append(f"probe {event[1]}")
        elif event[0] == "original":
            lines.append("forward")
    lines.append(f"result {result.result}")
    return lines


def compare_native(executable, scenarios):
    commands = "".join(native_input(case.inputs) for case, _ in scenarios)
    output = subprocess.run([str(executable.resolve())], input=commands, text=True, capture_output=True, check=True)
    lines = output.stdout.splitlines()
    index = 0
    for case, result in scenarios:
        expected = native_output(result)
        actual = lines[index:index + len(expected)]
        assert actual == expected, (case.name, actual, expected)
        index += len(expected)
    assert index == len(lines), lines[index:]


def compare_teardown(sample, executable):
    sockets = (ReadSample.fd, 2147483647)
    scenarios = (((), True), (sockets, True), (sockets, False))
    commands = []
    expected = []
    for recorded, ioctl in scenarios:
        events = sample.teardown(recorded, ioctl)
        commands.append("n")
        commands.extend(f"k {socket}" for socket in recorded)
        commands.append(f"r {int(ioctl)}")
        commands.append("r 1")  # Reset empties the vector even without ioctl.
        expected.extend(f"socket {event[1]} 0" for event in events if isinstance(event, tuple))
    if executable:
        trace = subprocess.run([str(executable.resolve())], input="\n".join(commands) + "\n",
                               text=True, capture_output=True, check=True)
        assert trace.stdout.splitlines() == expected, (trace.stdout, expected)
    return len(scenarios)


def check_installer_capture_boundary(image):
    installer = 0x36CC0
    pointer_slot = 0x4E77C0
    pointer_offset = 0x40
    slot_load = 0xD8BD01
    missing_read = 0xF34F08
    first_method, = struct.unpack_from("<Q", image, DESCRIPTOR_VTABLE)
    image_base = first_method - DESCRIPTOR_VTABLE_FIRST_METHOD
    runtime_state, = struct.unpack_from("<Q", image, pointer_slot)
    assert runtime_state and not image_base <= runtime_state + pointer_offset < image_base + len(image)

    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(image_base, (len(image) + 0xFFF) & ~0xFFF)
    cpu.mem_write(image_base, image)

    stack = 0x34000000000
    stack_pointer = stack + 0x20000 - 8
    return_address = stack + 0x1000
    cpu.mem_map(stack, 0x40000)
    cpu.mem_write(stack_pointer, struct.pack("<Q", return_address))
    cpu.reg_write(UC_X86_REG_RSP, stack_pointer)
    cpu.reg_write(UC_X86_REG_RCX, 0x30000012340)

    # Supply a synthetic TEB and a zero-filled PEB. The image's process heap
    # remains unmapped, so the first dependent read identifies the boundary.
    teb = 0x51000000000
    peb = teb + 0x2000
    cpu.mem_map(teb, 0x3000)
    cpu.reg_write(UC_X86_REG_GS_BASE, teb)
    cpu.mem_write(teb + 0x60, struct.pack("<Q", peb))

    pointer_loads = []
    faults = []
    binding_writes = []

    def observe_pointer(uc, _access, _address, size, _value, _data):
        pointer_loads.append((uc.reg_read(UC_X86_REG_RIP) - image_base, size))

    def observe_missing(uc, _access, address, size, _value, _data):
        faults.append((uc.reg_read(UC_X86_REG_RIP) - image_base, address, size))
        return False

    def observe_binding(uc, _access, address, size, _value, _data):
        binding_writes.append((uc.reg_read(UC_X86_REG_RIP) - image_base, address - image_base, size))

    cpu.hook_add(UC_HOOK_MEM_READ, observe_pointer,
                 begin=image_base + pointer_slot, end=image_base + pointer_slot + 7)
    cpu.hook_add(UC_HOOK_MEM_READ_UNMAPPED, observe_missing)
    cpu.hook_add(UC_HOOK_MEM_WRITE, observe_binding, begin=image_base + 0x49EBD0, end=image_base + 0x49EC37)
    try:
        cpu.emu_start(image_base + installer, return_address, count=100000)
    except UcError as error:
        if error.errno != UC_ERR_READ_UNMAPPED:
            raise

    assert (slot_load, 8) in pointer_loads, pointer_loads
    assert faults == [(missing_read, runtime_state + pointer_offset, 4)], faults
    assert not binding_writes, binding_writes
    print(f"candidate installer {installer:#x} at base {image_base:#x}: "
          f"RVA {missing_read:#x} needs unmapped DWORD at "
          f"[RVA {pointer_slot:#x}] + {pointer_offset:#x} = {runtime_state + pointer_offset:#x}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs="+", type=Path)
    parser.add_argument("--native", type=Path)
    parser.add_argument("--installer", action="store_true",
                        help="replay the candidate installer at the captured image base with a synthetic TEB and PEB")
    args = parser.parse_args()
    scenarios = tuple(cases())
    for path in args.images:
        image = path.read_bytes()
        sample = ReadSample(image)
        raw = []
        for case in scenarios:
            try:
                result = sample.replay(case.inputs)
                case.check(result)
            except AssertionError as error:
                raise AssertionError(f"{path}: {case.name}: {sample.events}") from error
            raw.append((case, result))
        if args.native:
            compare_native(args.native, raw)
        mode = "raw and C++" if args.native else "raw"
        print(f"{path}: {len(scenarios)} {mode} incoming wrapper cases passed")
        teardown_cases = compare_teardown(sample, args.native)
        print(f"{path}: {teardown_cases} {mode} socket teardown sequences passed")
        if args.installer:
            check_installer_capture_boundary(image)


if __name__ == "__main__":
    main()
