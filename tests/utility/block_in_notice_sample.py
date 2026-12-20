"""Replay module #39 completion requests and resource boundaries in both images."""

import argparse
import sys
from itertools import product
from pathlib import Path
import struct
import subprocess

from unicorn import (
    UC_ARCH_X86, UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_64, Uc, UcError,
)
from unicorn.x86_const import (
    UC_X86_REG_EFLAGS, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class NoticeSample(Sample):
    module = Sample.heap
    wrappers = module + 0x1000
    text = wrappers + 0x100
    beginning = wrappers + 0x1000
    records = beginning + 0x2000

    def __init__(self, image):
        super().__init__(image)
        self.now = 1234
        self.called = []
        self.next_alloc = self.records
        self.put("Q", 0x465688, self.base)
        self.put("3Q", self.queue + 0x98, self.beginning, self.beginning, self.beginning + 0x100)
        self.put("Q", 0x48DC08, self.exit + 0x400)
        self.stub(self.exit + 0x400, self.lowercase)
        self.stub(0x73BE0, lambda *_: None)
        for index, value in enumerate((b"Fixture Title", b"fixture title", b"Fixture Alternate", b"Fixture Shared")):
            self.cpu.mem_write(self.text + index * 0x20, value + b"\0")
        self.put("Q", self.wrappers + 8, self.text)
        self.put("Q", self.wrappers + 0x18, self.text + 0x40)
        self.put("Q", self.wrappers + 0x28, self.text + 0x60)
        for offset, value in ((0x8, self.wrappers), (0x18, self.text + 0x20),
                              (0xBA0, self.wrappers + 0x10), (0xBB0, self.wrappers + 0x20)):
            self.put("Q", self.module + offset, value)
        self.cpu.hook_add(UC_HOOK_CODE, self.record_arguments, begin=0x29890, end=0x29890)

    def duplicate(self, *_):
        address = self.next_alloc
        self.next_alloc += 0x40
        value = self.string(self.reg(UC_X86_REG_RCX))
        self.cpu.mem_write(address, value + b"\0")
        self.set(UC_X86_REG_RAX, address)

    def lowercase(self, *_):
        byte = self.reg(UC_X86_REG_RCX) & 255
        self.set(UC_X86_REG_RAX, ord(bytes([byte]).lower()))

    def string(self, address):
        return bytes(self.cpu.mem_read(address, 0x20)).split(b"\0", 1)[0]

    def record_arguments(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.queue
        state, = self.get("I", self.module + 0x94)
        reason, = self.get("I", self.module + 0xB9C)
        self.called.append((self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_R9), state, reason))

    def call(self, entry):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(entry, self.exit, count=10000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def observe(self, operation, *args):
        if operation == "b":
            self.set(UC_X86_REG_RSI, self.module)
            self.cpu.emu_start(0x70E39, 0x70E43, count=1)
            assert self.get("I", self.module + 0xB9C) == (0,)
        elif operation == "c":
            reason = self.get("I", self.module + 0xB9C)
            self.call(0x6CF80)
            assert self.get("I", self.module + 0xB9C) == reason
        elif operation == "r":
            reason, = args
            if reason in (2, 3):
                entry, end = (0x6E5F5, 0x6E608) if reason == 2 else (0x6D59A, 0x6D5AD)
                self.set(UC_X86_REG_RSI, self.module)
                self.cpu.emu_start(entry, end, count=10)
                assert self.reg(UC_X86_REG_RIP) == end
            else:
                old, = self.get("I", self.module + 0xB9C)
                if not old:
                    self.put("I", self.module + 0xB9C, reason)
        elif operation == "a":
            state, centered, restore, lowercase = args
            self.put("I", self.module + 0x94, state)
            self.put("B", self.module + 0x163, centered)
            self.put("B", self.config + 0x511, restore)
            self.put("B", self.config + 0x63D, lowercase)
            self.put("Q", self.queue + 0xA0, self.beginning)
            self.next_alloc = self.records
            self.called.clear()
            initial_reason, = self.get("I", self.module + 0xB9C)
            self.call(0x6F240)
            assert self.get("I", self.module + 0xB9C) == (initial_reason if state == 0 else 0,)
            end, = self.get("Q", self.queue + 0xA0)
            if end == self.beginning:
                assert not self.called
                return "-"
            assert end == self.beginning + 16 and len(self.called) == 1
            title_arg, message_arg, state_at_enqueue, reason_at_enqueue = self.called[0]
            assert (state_at_enqueue, reason_at_enqueue) == (0, initial_reason)
            assert title_arg == self.text + (0x20 if lowercase else 0)
            assert message_arg in (self.text + 0x40, self.text + 0x60)
            body = int(message_arg == self.text + 0x60)
            address, = self.get("Q", self.beginning)
            glyph, = self.get("B", address)
            kind, = self.get("I", address + 4)
            title, message, created, _, countdown, duration = self.get("6Q", address + 8)
            assert (created, countdown) == (self.now, self.now + 500)
            assert self.string(title) == self.string(title_arg)
            raw_body = self.string(message_arg)
            assert self.string(message) == (raw_body.lower() if lowercase else raw_body)
            return f"{body} {kind} {glyph} {duration}"
        return None


def verify_resources(cpu, image, base):
    resolver = struct.unpack_from("<Q", image, 0x3F1DC5)[0] - base
    context = struct.unpack_from("<Q", image, 0x4E77C8)[0]
    assert resolver == 0x800848 and not base <= context < base + len(image)
    stack, stop = 0x2001008, 0x2002000
    saved = cpu.context_save()
    faults, resource_reads = [], []

    def fault(uc, _access, address, size, *_):
        faults.append((uc.reg_read(UC_X86_REG_RIP) - base, address, size))
        return False

    cpu.hook_add(UC_HOOK_MEM_INVALID, fault)
    cpu.hook_add(UC_HOOK_MEM_READ, lambda *_: resource_reads.append(True),
                 begin=base + 0x467588, end=base + 0x4675C5)
    for entry, resource in ((0x8A5745, 0x467588), (resolver, 0x467591), (resolver, 0x4675A3), (resolver, 0x4675B7)):
        cpu.context_restore(saved)
        faults.clear()
        cpu.mem_write(stack, struct.pack("<Q", stop))
        cpu.reg_write(UC_X86_REG_RSP, stack)
        cpu.reg_write(UC_X86_REG_RCX, base + resource)
        cpu.reg_write(UC_X86_REG_EFLAGS, 0x202)
        try:
            cpu.emu_start(base + entry, stop, count=500000)
        except UcError:
            assert faults == [(0xACC154, context, 8)], (entry, resource, faults)
        else:
            raise AssertionError("expected an unmapped resolver input")
    assert not resource_reads


def verify_factory(cpu, base):
    stack, text, module, heap = 0x2001000, 0x2003000, 0x2005000, 0x2006000
    reason_address = module + 0xB9C
    slot = base + 0x49EDE0
    cpu.mem_write(text, b"Fixture Title\0")
    cpu.mem_write(text + 0x20, b"Fixture Title\0")
    allocations, resources, reason_writes = [], [], []

    def stub(address, handle):
        def on_call(uc, *_):
            args = (uc.reg_read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
            uc.reg_write(UC_X86_REG_RAX, handle(*args) or 0)

        cpu.mem_write(address, b"\xc3")
        cpu.hook_add(UC_HOOK_CODE, on_call, begin=address, end=address)

    def import_stub(slot_rva, address, handle):
        cpu.mem_write(base + slot_rva, struct.pack("<Q", address))
        stub(address, handle)

    def allocate(size, *_):
        address = module if not allocations else heap + (len(allocations) - 1) * 0x1000
        assert address + size <= 0x2020000
        allocations.append((address, size))
        return address

    def resource(pointer, *_):
        resources.append(pointer - base)
        return text

    def fill(address, byte, length):
        assert address >= reason_address + 4 or address + length <= reason_address
        cpu.mem_write(address, bytes([byte & 255]) * length)
        return address

    import_stub(0x48DB78, text + 0x100, allocate)
    import_stub(0x48DAC8, text + 0x110, lambda *_: text + 0x20)
    import_stub(0x48DC08, text + 0x120, lambda byte, *_: ord(bytes([byte & 255]).lower()))
    for rva, handle in (
        (0x8A5745, resource), (0x800848, resource), (0x42BF60, lambda *_: None),
        (0x42C010, lambda *_: 123), (0x4228C0, lambda *_: 1234000),
        (0x464420, lambda pointer, *_: len(bytes(cpu.mem_read(pointer, 0x20)).split(b"\0", 1)[0])),
        (0x4643E0, fill), (0x4226E0, lambda *_: None),
    ):
        stub(base + rva, handle)
    cpu.ctl_flush_tb()

    def on_write(uc, _access, address, size, *_):
        if address < reason_address + 4 and address + size > reason_address:
            reason_writes.append(uc.reg_read(UC_X86_REG_RIP) - base)

    cpu.hook_add(UC_HOOK_MEM_WRITE, on_write, begin=module, end=module + 0xBCF)
    saved = cpu.context_save()
    for reason in (1, 0x5A5A5A5A):
        allocations.clear()
        resources.clear()
        reason_writes.clear()
        cpu.context_restore(saved)
        cpu.reg_write(UC_X86_REG_RSP, stack)
        cpu.mem_write(module, b"\xa5" * 0xBD0)
        cpu.mem_write(reason_address, struct.pack("<I", reason))
        cpu.mem_write(slot, bytes(8))
        cpu.emu_start(base + 0x3E03C, base + 0x3E058, count=18000)
        assert cpu.reg_read(UC_X86_REG_RIP) == base + 0x3E058
        assert allocations[0] == (module, 0xBD0)
        assert resources == [0x467588, 0x467591, 0x4675A3, 0x4675B7]
        assert struct.unpack("<Q", cpu.mem_read(slot, 8)) == (module,)
        assert struct.unpack("<Q", cpu.mem_read(module, 8)) == (base + 0x469848,)
        assert struct.unpack("<I", cpu.mem_read(module + 0x94, 4)) == (0,)
        assert bytes(cpu.mem_read(module + 0xB98, 8)) == b"\0\0\xa5\xa5" + struct.pack("<I", reason)
        assert not reason_writes, reason_writes


def operations():
    for state, centered, restore, lowercase, reason in product(range(6), range(2), range(2), range(2), range(6)):
        yield "b",
        yield "r", reason
        yield "a", state, centered, restore, lowercase
        # A following completion distinguishes clears from the state-zero early return.
        yield "a", 5, 0, 0, lowercase
    yield "b",
    yield "r", 2
    yield "r", 3
    yield "r", 1
    yield "c",
    yield "a", 4, 1, 0, 0
    yield "b",
    yield "r", 1
    yield "r", 2
    yield "a", 4, 1, 0, 1
    yield "b",
    yield "r", 2
    yield "c",
    yield "b",
    yield "a", 4, 1, 0, 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    events = tuple(operations())
    stream = "\n".join(" ".join(map(str, event[:-1] if event[0] == "a" else event)) for event in events)
    native = subprocess.run([str(args.native.resolve())], input=stream + "\n", text=True, check=True,
                            capture_output=True).stdout.splitlines()
    for image in args.images:
        data = image.read_bytes()
        base = struct.unpack_from("<Q", data, 0x46A620)[0] - 0x82EC0
        cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        cpu.mem_map(base, len(data))
        cpu.mem_write(base, data)
        cpu.mem_map(0x2000000, 0x20000)
        verify_resources(cpu, data, base)
        verify_factory(cpu, base)
        sample = NoticeSample(data)
        checkpoints = 0
        for event in events:
            output = sample.observe(*event)
            if output is not None:
                assert output == native[checkpoints], (image, event, output, native[checkpoints])
                checkpoints += 1
        assert checkpoints == len(native)
        print(f"{image.parent.name}: {checkpoints} completion checkpoints, four resource bounds, "
              "two factory replays preserve the uninitialized reason")


if __name__ == "__main__":
    main()
