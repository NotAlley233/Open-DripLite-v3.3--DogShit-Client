"""Audit the captured HUD status slot, message resources and stage-6 ordering."""

import argparse
from pathlib import Path
import struct
import sys

from capstone import CS_AC_READ
from capstone.x86_const import X86_OP_MEM, X86_OP_REG
from unicorn import (
    UC_ARCH_X86, UC_ERR_READ_UNMAPPED, UC_ERR_WRITE_UNMAPPED, UC_HOOK_CODE, UC_HOOK_MEM_INVALID,
    UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_READ_UNMAPPED, UC_MEM_WRITE_UNMAPPED, UC_MODE_64, Uc, UcError,
)
from unicorn.x86_const import (
    UC_X86_REG_GS_BASE, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R12, UC_X86_REG_R13, UC_X86_REG_R15, UC_X86_REG_RIP,
    UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM6,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import ProducerSample

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from target_indicator_slot_audit import relative_references
from image_index import Image, make_decoder
from module_index import load_base


CONFIG_ALIAS, CONFIG_SLOT = 0x465688, 0x4A4E98
RING_ALIAS, RING_SLOT = 0x465670, 0x49EC38
POLL_CHECK_ALIAS, POLL_CHECK_SLOT = 0x4651E8, 0x49EC58
NOTICE_OBJECT, RESOURCE_RESOLVER_SLOT = 0x49ED98, 0x75D565
RESOURCE_RESOLVER, RESOURCE_CONTEXT_SLOT = 0x8370E7, 0x4E77C8
ATTACH_CONTEXT_SLOT = 0x4E77C0
FIRMWARE_ALIAS, FIRMWARE_IAT = 0x48D7F8, 0x10C9220
RESOURCES = (0x4673C1, 0x4673D7, 0x4673F8, 0x467412, 0x467421, 0x467439, 0x467452, 0x46746C)
OBFUSCATED_REFERENCES = {0x1009CE0, 0x1009D09, 0x100A4A3, 0x100A556}


def verify_references(image, base):
    config, = image.unpack("Q", CONFIG_SLOT)
    ring_wrapper, = image.unpack("Q", RING_SLOT)
    notice, = image.unpack("Q", NOTICE_OBJECT)
    assert image.unpack("Q", CONFIG_ALIAS) == (base + CONFIG_SLOT,)
    assert image.unpack("Q", RING_ALIAS) == (base + RING_SLOT,)
    assert image.unpack("Q", POLL_CHECK_ALIAS) == (base + POLL_CHECK_SLOT,)
    poll_check, = image.unpack("Q", POLL_CHECK_SLOT)
    for pointer, slot in ((base + CONFIG_SLOT, CONFIG_ALIAS), (config, CONFIG_SLOT),
                          (base + RING_SLOT, RING_ALIAS), (ring_wrapper, RING_SLOT),
                          (notice, NOTICE_OBJECT)):
        data = struct.pack("<Q", pointer)
        assert image.data.find(data) == image.data.rfind(data) == slot
    assert all(pointer and not base <= pointer < base + len(image.data)
               for pointer in (config, ring_wrapper, notice, poll_check))
    for offset in range(1, 8):
        assert struct.pack("<Q", config + offset) not in image.data

    targets = {address + offset for address in (CONFIG_SLOT, CONFIG_ALIAS, RING_SLOT, RING_ALIAS,
                                                POLL_CHECK_SLOT, POLL_CHECK_ALIAS)
               for offset in range(8)}
    references = relative_references(image, targets)
    assert set(references) == {CONFIG_ALIAS, RING_ALIAS, POLL_CHECK_ALIAS}, references.keys()
    assert references[RING_ALIAS] == {("rip", address, "mov")
                                      for address in (0x5C15, 0x29274, 0x2965D, 0x38D61)}
    assert references[POLL_CHECK_ALIAS] == {("rip", 0x5B73, "mov")}
    sites = references[CONFIG_ALIAS]
    decoder = make_decoder()
    for kind, site, mnemonic in sites | references[RING_ALIAS] | references[POLL_CHECK_ALIAS]:
        instruction = next(decoder.disasm(image.read(site, 15), site, 1))
        target, source = instruction.operands
        assert kind == "rip" and mnemonic == "mov"
        assert target.type == X86_OP_REG and source.type == X86_OP_MEM
        assert source.size == 8 and source.access == CS_AC_READ
    text_section = next(section for section in image.sections if section.name == ".text")
    obfuscated = {site for _, site, _ in sites if site not in text_section}
    assert len(sites) == 324 and obfuscated == OBFUSCATED_REFERENCES
    return sites


def check_capture_boundary(image, base):
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, len(image.data))
    cpu.mem_write(base, image.data)
    stack_start, rsp, stop = 0x2000000, 0x2010008, 0x2020000
    cpu.mem_map(stack_start, 0x30000)
    context = cpu.context_save()
    faults = []

    def record_fault(uc, access, address, size, _value, _data):
        faults.append((uc.reg_read(UC_X86_REG_RIP) - base, access, address, size))
        return False

    cpu.hook_add(UC_HOOK_MEM_INVALID, record_fault)

    def replay(entry, argument, expected, registers=()):
        faults.clear()
        cpu.context_restore(context)
        cpu.mem_write(rsp, struct.pack("<Q", stop))
        cpu.reg_write(UC_X86_REG_RSP, rsp)
        cpu.reg_write(UC_X86_REG_RCX, argument)
        for register, value in registers:
            cpu.reg_write(register, value)
        try:
            cpu.emu_start(base + entry, stop, count=500000)
        except UcError as error:
            assert error.errno == UC_ERR_READ_UNMAPPED, error
        else:
            raise AssertionError(f"RVA {entry:#x} did not reach an unmapped read")
        assert faults == [expected], (entry, argument, faults)

    config, = image.unpack("Q", CONFIG_SLOT)
    notice, = image.unpack("Q", NOTICE_OBJECT)
    replay(0xA7BB0, notice, (0xA7BD5, UC_MEM_READ_UNMAPPED, config + 4, 4))
    replay(0x3C100, rsp + 0x100, (0x1000D16, UC_MEM_READ_UNMAPPED, 0x60, 8))

    # Supply the GS input without replacing the captured object behind 0x4e77c0.
    gs = 0x2100000
    cpu.mem_map(gs, 0x2000)
    cpu.mem_write(gs + 0x60, struct.pack("<Q", gs + 0x1000))
    attach_context, = image.unpack("Q", ATTACH_CONTEXT_SLOT)
    attach_reads, permission_writes = [], []
    cpu.hook_add(UC_HOOK_MEM_READ,
                 lambda uc, _access, address, size, *_: attach_reads.append(
                     (uc.reg_read(UC_X86_REG_RIP) - base, address - base, size)),
                 begin=base + ATTACH_CONTEXT_SLOT, end=base + ATTACH_CONTEXT_SLOT + 7)
    cpu.hook_add(UC_HOOK_CODE, lambda _uc, address, *_: permission_writes.append(address),
                 begin=base + 0x100B0A6, end=base + 0x100B0A6)
    replay(0x3D560, 0, (0x9649D1, UC_MEM_READ_UNMAPPED, attach_context + 0x40, 4),
           ((UC_X86_REG_GS_BASE, gs), (UC_X86_REG_RDX, 1), (UC_X86_REG_R8, rsp + 0x100)))
    assert attach_reads == [(0x9B0ED9, ATTACH_CONTEXT_SLOT, 8)] and not permission_writes

    ring, = image.unpack("Q", RING_SLOT)
    previous, = image.unpack("Q", 0x49EA58)
    assert image.read(0x49EC93, 1) == b"\0"
    frame = rsp + 0x100
    attach_reads.clear()
    for delta, gs_base, expected in (
        (14999, 0, (0x5C1F, UC_MEM_READ_UNMAPPED, ring, 8)),
        (15000, 0, (0xA871E6, UC_MEM_READ_UNMAPPED, 0x60, 8)),
        (15000, gs, (0x92641C, UC_MEM_READ_UNMAPPED, attach_context + 0x40, 4)),
    ):
        cpu.mem_write(frame + 0x50, struct.pack("<Q", previous + delta))
        replay(0x5B43, 6, expected, ((UC_X86_REG_RSI, frame), (UC_X86_REG_GS_BASE, gs_base)))
    assert attach_reads == [(0xEE033D, ATTACH_CONTEXT_SLOT, 8)]

    assert image.unpack("Q", RESOURCE_RESOLVER_SLOT) == (base + RESOURCE_RESOLVER,)
    resource_context, = image.unpack("Q", RESOURCE_CONTEXT_SLOT)
    assert len({config, attach_context, resource_context}) == 3
    resource_reads, context_reads = [], []
    cpu.hook_add(UC_HOOK_MEM_READ, lambda _uc, _access, address, *_: resource_reads.append(address),
                 begin=base + RESOURCES[0], end=base + 0x467486)
    cpu.hook_add(UC_HOOK_MEM_READ,
                 lambda uc, _access, address, size, *_: context_reads.append(
                     (uc.reg_read(UC_X86_REG_RIP) - base, address - base, size)),
                 begin=base + RESOURCE_CONTEXT_SLOT, end=base + RESOURCE_CONTEXT_SLOT + 7)
    for resource in RESOURCES:
        replay(RESOURCE_RESOLVER, base + resource,
               (0xACC154, UC_MEM_READ_UNMAPPED, resource_context, 8))
    assert not resource_reads, resource_reads
    assert context_reads == [(0xEA6C4B, RESOURCE_CONTEXT_SLOT, 8)] * len(RESOURCES), context_reads
    print(f"  Stage-6 read at RVA 0xa7bd5 reached {config + 4:#x}. "
          f"All {len(RESOURCES)} resource calls reached {resource_context:#x} at RVA 0xacc154.")
    print(f"  Synthetic GS input advanced process attach to {attach_context + 0x40:#x} at RVA 0x9649d1.")
    print(f"  Panel polling reached ring wrapper {ring:#x} before the 15000 ms threshold, "
          f"and protected readiness data {attach_context + 0x40:#x} at it.")


def check_config_prefix(image, base):
    # Execute the direct-jump fragments in .^ls with the original pointer first.
    paths = (
        (0x1009CE0, 0x100A3E6, 0x1009CF0, UC_MEM_READ_UNMAPPED, 0, 1),
        (0x1009D09, 0x1009B95, 0x1009B8D, UC_MEM_READ_UNMAPPED, 0, 1),
        (0x100A4A3, 0x1009D65, 0x100A4AE, UC_MEM_READ_UNMAPPED, 8, 8),
        (0x100A556, 0x100A3EC, 0x100A5D7, UC_MEM_WRITE_UNMAPPED, 0, 1),
    )
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, len(image.data))
    cpu.mem_write(base, image.data)
    faults = []
    observed = []
    captured, = image.unpack("Q", CONFIG_SLOT)
    fixture = 0x2100000
    cpu.mem_map(fixture, 0x1000)

    def on_fault(uc, access, address, size, _value, _data):
        faults.append((uc.reg_read(UC_X86_REG_RIP) - base, access, address, size))
        return False

    def on_access(uc, _access, address, size, _value, _data):
        observed.append((uc.reg_read(UC_X86_REG_RIP) - base, address - fixture, size))

    cpu.hook_add(UC_HOOK_MEM_INVALID, on_fault)
    cpu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, on_access, begin=fixture, end=fixture + 15)
    original = struct.pack("<IIQ", 0, 0x31424354, 5000)
    for entry, stop, site, access, offset, size in paths:
        faults.clear()
        cpu.mem_write(base + CONFIG_SLOT, struct.pack("<Q", captured))
        cpu.reg_write(UC_X86_REG_RDX, 35001)
        try:
            cpu.emu_start(base + entry, base + stop, count=40)
        except UcError as error:
            expected = UC_ERR_WRITE_UNMAPPED if access == UC_MEM_WRITE_UNMAPPED else UC_ERR_READ_UNMAPPED
            assert error.errno == expected, error
        else:
            raise AssertionError(f"RVA {site:#x} did not reach the configuration boundary")
        assert faults == [(site, access, captured + offset, size)]

        cpu.mem_write(base + CONFIG_SLOT, struct.pack("<Q", fixture))
        cpu.mem_write(fixture, original)
        observed.clear()
        cpu.emu_start(base + entry, base + stop, count=40)
        assert cpu.reg_read(UC_X86_REG_RIP) == base + stop
        assert observed == [(site, offset, size)], (entry, observed)
        expected = b"\x01" + original[1:] if access == UC_MEM_WRITE_UNMAPPED else original
        assert bytes(cpu.mem_read(fixture, len(original))) == expected
        if offset == 8:
            assert cpu.reg_read(UC_X86_REG_RDX) == 30001
    return len(paths)


def check_config_polling(image, base):
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, len(image.data))
    cpu.mem_write(base, image.data)
    cpu.mem_map(0x2000000, 0x30000)
    rsp, config = 0x2010008, 0x2020000
    firmware_buffer = config + 0x100
    first_window_name, second_window_name, body = (config + offset for offset in (0x200, 0x300, 0x400))

    def put_pointer(address, value):
        cpu.mem_write(address, struct.pack("<Q", value))

    put_pointer(base + CONFIG_SLOT, config)
    put_pointer(first_window_name + 8, first_window_name + 0x10)
    put_pointer(second_window_name + 8, second_window_name + 0x10)
    cpu.reg_write(UC_X86_REG_RSP, rsp)
    cpu.reg_write(UC_X86_REG_R15, first_window_name)
    cpu.reg_write(UC_X86_REG_R12, second_window_name)
    context = cpu.context_save()

    def stub(address, handle):
        def on_call(uc, _address, _size, _data):
            args = tuple(uc.reg_read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            uc.reg_write(UC_X86_REG_RAX, handle(*args) or 0)

        cpu.mem_write(address, b"\xc3")
        cpu.hook_add(UC_HOOK_CODE, on_call, begin=address, end=address)

    sleeps, dialogs, writes, checks = [], [], [], []
    firmware_calls, allocations = [], []
    firmware_bytes = bytes.fromhex("00030200080000007f04000000000000")
    query_size = read_size = len(firmware_bytes)

    def read_firmware(provider, table, buffer, size):
        firmware_calls.append((provider, table, buffer, size))
        if buffer and read_size:
            cpu.mem_write(buffer, firmware_bytes)
        return read_size if buffer else query_size

    def allocate(size, *_):
        allocations.append(size)
        return firmware_buffer

    imports = (
        (0x48D900, 0x10C9328, lambda delay, *_: sleeps.append(delay)),  # Sleep
        (0x48D9B0, 0x10C93D8, lambda *_: 0x5555),  # FindWindowA
        (0x48D9D8, 0x10C9400, lambda *_: 0x5555),  # GetForegroundWindow
        (0x48D9B8, 0x10C93E0, lambda *_: 0),  # GetAsyncKeyState
        (0x48DA20, 0x10C9448, lambda *args: dialogs.append((args, len(writes)))),  # MessageBoxA
        (FIRMWARE_ALIAS, FIRMWARE_IAT, read_firmware),  # GetSystemFirmwareTable
    )
    for index, (slot, iat, handle) in enumerate(imports):
        assert image.unpack("Q", slot) == image.unpack("Q", iat)
        address = config + 0x500 + index * 0x10
        put_pointer(base + slot, address)
        stub(address, handle)
    stub(base + 0x422600, allocate)
    timestamp = 5000
    clock_values = iter(())
    stub(base + 0x4228C0, lambda *_: (timestamp + next(clock_values)) * 1000)
    stub(base + 0x83C990, lambda *_: body)
    stub(base + 0x42E281, lambda *_: None)

    def on_write(uc, _access, address, size, value, _data):
        writes.append((uc.reg_read(UC_X86_REG_RIP) - base, address, size, value))

    def on_compare(uc, _address, _size, _data):
        checks.append((len(sleeps), len(writes), uc.reg_read(UC_X86_REG_RDX)))

    cpu.hook_add(UC_HOOK_MEM_WRITE, on_write, begin=config, end=firmware_buffer + 0x0F)
    cpu.hook_add(UC_HOOK_CODE, on_compare, begin=base + 0x1009D65, end=base + 0x1009D65)

    # The startup fragment publishes the base of the buffer it allocated for RSMB.
    assert firmware_import_name(image) == ("KERNEL32.dll", "GetSystemFirmwareTable")
    provider = 0x52534D42
    for query_size, read_size, stop in (
        (0, 0, 0x100E950),
        (len(firmware_bytes), 0, 0x100E9DB),
        (len(firmware_bytes), len(firmware_bytes), 0x100CE82),
    ):
        cpu.context_restore(context)
        firmware_calls.clear()
        allocations.clear()
        put_pointer(rsp + 0xF8, 0)
        cpu.emu_start(base + 0x100CDC2, base + stop, count=300)
        assert cpu.reg_read(UC_X86_REG_RIP) == base + stop
        expected_calls = [(provider, 0, 0, 0)]
        if query_size:
            expected_calls.append((provider, 0, firmware_buffer, query_size))
        assert firmware_calls == expected_calls
        assert allocations == ([query_size] if query_size else [])
        pointer, = struct.unpack("<Q", cpu.mem_read(rsp + 0xF8, 8))
        assert pointer == (firmware_buffer if read_size else 0)
        if read_size:
            assert cpu.reg_read(UC_X86_REG_R13) == firmware_buffer + len(firmware_bytes)

    # Each polling replay retains the stack slot written by the successful query.
    cases = ((1, (), 0, 0), (0, (30_001,), 1, 100), (0, (30_000, 30_001), 0xA5, 200))
    for closed, elapsed_ms, permission, iterations in cases:
        cpu.context_restore(context)
        sleeps.clear()
        dialogs.clear()
        writes.clear()
        checks.clear()
        clock_values = iter(elapsed_ms)
        config_bytes = struct.pack("<IIQ", closed, 0x31424354, timestamp)
        expected_firmware = firmware_bytes
        cpu.mem_write(config, config_bytes)
        cpu.mem_write(firmware_buffer, firmware_bytes)
        cpu.mem_write(base + 0x49EC93, bytes([permission]))
        cpu.emu_start(base + 0x1009CE0, base + 0x1009CF8, count=500000)
        assert cpu.reg_read(UC_X86_REG_RIP) == base + 0x1009CF8
        assert sleeps == [10] * max(0, iterations - 1)
        assert checks == [(index * 100 - 1, index * 100, value) for index, value in enumerate(elapsed_ms, 1)]
        expected_writes = [(0x100B0A6, firmware_buffer + 4, 1, permission)] * iterations
        if iterations:
            expected_writes.append((0x100A5D7, config, 1, 1))
            expected_firmware = firmware_bytes[:4] + bytes([permission]) + firmware_bytes[5:]
        assert writes == expected_writes
        assert dialogs == ([((0, body, 0, 0x40010), iterations)] if iterations else [])
        assert bytes(cpu.mem_read(config, len(config_bytes))) == b"\x01" + config_bytes[1:]
        assert bytes(cpu.mem_read(firmware_buffer, len(expected_firmware))) == expected_firmware


def firmware_import_name(image):
    directory, size = image.directory(1)
    for descriptor in range(directory, directory + size - 19, 20):
        lookup, _, _, name, address = image.unpack("5I", descriptor)
        if not name:
            break
        while target := image.unpack("Q", lookup)[0]:
            if address == FIRMWARE_IAT:
                assert target >> 63 == 0
                return image.string(name), image.string(target + 2)
            lookup += 8
            address += 8
    raise AssertionError("firmware import is absent")


def check_dispatch(image, base):
    sample = ProducerSample(image.data)
    phase = sample.context + 0x300
    dispatcher = sample.context + 0x400
    panel_list = sample.context + 0x800
    panel_records = sample.context + 0xa00
    ring_wrapper = sample.context + 0x900
    ring = sample.base + 0x100000
    sample.cpu.mem_map(ring, 0x1000)
    sample.put("I", phase, 6)
    sample.put("Q", 0x49EA48, dispatcher)
    sample.put("2Q", dispatcher + 6 * 0x18, sample.list, sample.list + 8)
    sample.put("B", dispatcher + 0x1C8 + 6, 1)
    sample.put("Q", sample.list, sample.queue)
    vtable_slot = image.unpack("Q", 0x467908)[0] - base + 0x10 + 0x38
    callback = image.unpack("Q", vtable_slot)[0] - base
    assert callback == 0xA7BB0
    assert tuple(image.unpack("Q", 0x46C5E0 + offset)[0] - base for offset in (0x10, 0x20, 0x30, 0x38)) == (
        0xA8120, 0x49090, 0xA8140, 0xA7BB0)
    assert image.read(0x49090, 1) == b"\xc3"
    sample.put("Q", sample.queue, sample.vtable)
    sample.put("Q", sample.vtable + 0x38, callback)
    sample.put("Q", 0x465680, dispatcher + 0x200)
    sample.put("Q", 0x465678, dispatcher + 0x201)
    sample.put("B", dispatcher + 0x201, 1)
    sample.put("Q", 0x465670, ring_wrapper)
    sample.put("2Q", ring_wrapper, ring_wrapper + 8, ring)
    sample.put("Q", 0x49EC48, panel_list)
    sample.put("4Q", panel_list, panel_records, panel_records, panel_records + 0x90, 3)
    for slot in (0x4651F0, 0x4651F8, 0x465208):
        sample.put("Q", slot, ring_wrapper + 0x10)

    sample.stub(0xE8D20, lambda *_: sample.set(UC_X86_REG_RAX, sample.context))

    def copy(*_):
        destination, source, size = (sample.reg(reg) for reg in
                                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        sample.cpu.mem_write(destination, bytes(sample.cpu.mem_read(source, size)))

    sample.stub(0x4643C0, copy)
    sample.stub(0x464420, lambda *_: sample.set(UC_X86_REG_RAX, len(sample.string(sample.reg(UC_X86_REG_RCX)))))
    sample.stub(0x4643E0, lambda *_: sample.cpu.mem_write(sample.reg(UC_X86_REG_RCX),
                                                       bytes(sample.reg(UC_X86_REG_R8))))
    sample.stub(0x464370, lambda *_: None)
    seen = []
    for site in (0xA7BD5, 0xA7CCC, 0x5D04, 0x5E34):
        sample.cpu.hook_add(UC_HOOK_CODE, lambda _uc, address, *_: seen.append(address),
                            begin=site, end=site)
    status_writes = []
    stamp = sample.config + 4
    sample.cpu.hook_add(UC_HOOK_MEM_WRITE,
                        lambda _uc, _access, address, size, value, *_: status_writes.append(
                            (sample.reg(UC_X86_REG_RIP), address - stamp, size, value)),
                        begin=stamp, end=stamp + 3)
    def dispatch():
        seen.clear()
        status_writes.clear()
        sample.now = 1000
        sample.put("Q", sample.stack, sample.exit)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, sample.context)
        sample.set(UC_X86_REG_RDX, phase)
        sample.cpu.emu_start(0x58F0, sample.exit, count=50000)
        assert sample.reg(UC_X86_REG_RIP) == sample.exit

    # Use the constructor's actual latch and phase registration before the initial zero-state dispatch.
    stage_storage = sample.list + 0x100
    sample.put("3Q", sample.queue + 0x60, stage_storage, stage_storage, stage_storage + 4)
    sample.put("B", sample.queue + 0x190, 0xff)
    sample.set(UC_X86_REG_RSP, sample.stack - 8)
    sample.set(UC_X86_REG_RSI, sample.queue)
    sample.set(UC_X86_REG_XMM6, 0)
    sample.cpu.emu_start(0x45904, 0x45961, count=5000)
    assert sample.reg(UC_X86_REG_RIP) == 0x45961
    assert sample.get("2B", sample.queue + 0x84) == (1, 0)
    assert sample.get("I", stage_storage) == (6,)
    assert sample.get("B", sample.queue + 0x190) == (0,)
    sample.put("B", sample.config + 0x631, 0)
    for enable in (0, 1, 0xff):
        sample.put("B", sample.config + 0x628, enable)
        sample.call(0xA8120, 1000)
        assert sample.reg(UC_X86_REG_RAX) == enable
    sample.put("B", sample.config + 0x628, 1)
    sample.put("I", sample.config + 4, 0)
    dispatch()
    initial = (0x3472A2E5, 0x2E, None, b"Initial")
    assert seen == [0xA7BD5]
    assert not status_writes
    assert sample.notices() == [initial]
    assert sample.get("B", sample.queue + 0x190) == (1,)

    sample.put("2I", ring, 1, 0)
    sample.put("B", ring + 8, 7)
    sample.put("i", ring + 0x10, -27)
    sample.put("I", sample.config + 4, 2)
    dispatch()
    assert seen == [0xA7BD5, 0xA7CCC, 0x5D04, 0x5E34], seen
    assert status_writes == [(0xA7CCC, 0, 4, 0)]
    notices = [initial, (0x074A79E4, 0x3A, None, b"Red")]
    assert sample.notices() == notices
    assert sample.get("I", sample.config + 4) == (0,)
    assert sample.get("i", panel_list + 0x20) == (-27,)
    assert sample.get("I", ring + 4) == (1,)

    # All possible tag bytes traverse the actual queue and switch with one safe fixture slot.
    for tag in range(256):
        sample.put("2I", ring, 1, 0)
        sample.cpu.mem_write(ring + 8, bytes(0x408))
        sample.put("B", ring + 8, tag)
        if tag == 3:
            sample.put("iB3xIB", ring + 0x10, -1, 1, 0xff208040, 0)
            sample.cpu.mem_write(ring + 0x1d, b"Title\0")
            sample.cpu.mem_write(ring + 0x3d, b"Body\0")
        elif tag == 6:
            sample.put("B", ring + 0x10, 0x72)
        elif tag == 7:
            sample.put("i", ring + 0x10, 31)
        dispatch()
        assert seen == [0xA7BD5, 0x5D04] + ([0x5E34] if tag == 7 else []), (tag, seen)
        assert not status_writes, (tag, status_writes)
        assert sample.get("I", sample.config + 4) == (0,)
        assert sample.get("I", ring + 4) == (1,)
        assert sample.notices() == notices
        assert sample.get("Q", panel_list + 8) == (panel_records + (0x30 if tag in (3, 4) else 0),)
        assert sample.get("iB", panel_list + 0x20) == (31 if tag >= 7 else -27, 0x72 if tag >= 6 else 0)
    check_gate_results(sample, dispatcher, panel_list, ring)
    return 256


def check_gate_results(sample, dispatcher, panel_list, ring):
    check_pointer = sample.objects + 0x900
    check_data = check_pointer + 0x10
    sample.put("Q", POLL_CHECK_ALIAS, check_pointer)
    sample.put("Q", check_pointer, check_data)
    sample.put("B", dispatcher + 0x201, 0)
    sample.put("2I", ring, 1, 0)
    sample.put("B", ring + 8, 7)
    sample.put("i", ring + 0x10, -44)
    sample.put("Q", 0x49EA58, 1000)
    sample.put("Q", sample.context + 0x50, 16000)
    calls = []

    def inspect(*_):
        destination = sample.reg(UC_X86_REG_RCX)
        assert sample.reg(UC_X86_REG_RDX) == check_data
        calls.append(destination - sample.reg(UC_X86_REG_RSP) - 8)
        sample.put("2Q", destination, check_data, 0)

    sample.stub(0x40F0, inspect)
    for marker, token, expected_calls, accepted in (
        (0, 1, [0x50], False),
        (0x2699B48C, 0, [0x50, 0x38], False),
        (0x2699B48C, 1, [0x50, 0x38], True),
    ):
        calls.clear()
        sample.put("I4xQ", check_data, marker, token)
        sample.set(UC_X86_REG_RSP, sample.stack - 8)
        sample.set(UC_X86_REG_RSI, sample.context)
        sample.set(UC_X86_REG_RCX, 6)
        stop = 0x5C30 if accepted else 0x623D
        sample.cpu.ctl_flush_tb()
        sample.cpu.emu_start(0x5B43, stop, count=5000)
        assert calls == expected_calls
        assert sample.reg(UC_X86_REG_RIP) == stop
        assert sample.get("Q", 0x49EA58) == (16000 if accepted else 1000,)
        assert sample.get("I", ring + 4) == (int(accepted),)
        assert sample.get("iB", panel_list + 0x20) == (-44 if accepted else 31, 0x72)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    references = []
    for path in args.images:
        image = Image(path)
        base = load_base(image)
        print(path)
        references.append(verify_references(image, base))
        check_capture_boundary(image, base)
        config_paths = check_config_prefix(image, base)
        check_config_polling(image, base)
        tags = check_dispatch(image, base)
        print(f"  {config_paths} protected configuration paths and {tags} panel tags preserve independent HUD state.")
        print("  RSMB query failures publish no buffer. Polling writes the allocated RSMB header byte "
              "and preserves the HUD status dword after 0, 100 or 200 iterations.")
        print("  Original phase 6 generated the cold zero-status notice and processed nonzero status before panel events.")
        print("  Three synthetic readiness results verified timestamp, pending slot and panel count changes.")
    assert references[0] == references[1]
    print("Both images have the same 324 direct configuration alias references and four ring alias references.")


if __name__ == "__main__":
    main()
