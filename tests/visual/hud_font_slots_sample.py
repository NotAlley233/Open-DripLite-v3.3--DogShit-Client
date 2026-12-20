"""Audit captured font slots, atlas lifetime, and the first attach and detach reads."""

import argparse
from pathlib import Path
import struct
import sys

from capstone import CS_AC_READ
from capstone.x86_const import X86_OP_MEM, X86_OP_REG
from unicorn import (
    UC_ARCH_X86, UC_ERR_READ_UNMAPPED, UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE, UC_MEM_READ_UNMAPPED, UC_MODE_64, Uc, UcError,
)
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R12, UC_X86_REG_R13, UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from target_indicator_slot_audit import relative_references
from image_index import Image, make_decoder
from module_index import load_base


FONT_SLOTS = {
    0x49EC60: (0x4651F0, 49),
    0x49EC68: (0x4651F8, 11),
    0x49EC70: (0x465208, 15),
    0x49EC78: (0x465D70, 2),
}
CONSTRUCTOR, THUNK = 0x45D0, 0x10057E4
VIRTUALS = {0x465AF8: 0x1DAA0, 0x465B00: 0x1DCE0,
            0x465B18: 0xE020, 0x465B28: 0xE2B0, 0x465B30: 0xE6F0}
ENTRY, TLS_CALLBACK = 0x10EB3C8, 0x132D078
EXTERNAL_SLOT, EXTERNAL_LOAD = 0x4E77C0, 0x16A7372
ATTACH_STOP, DETACH_STOP = 0x150D055, 0x13FAA9A


def only_at(image, value, rva):
    packed = struct.pack("<Q", value)
    assert image.data.find(packed) == image.data.rfind(packed) == rva, (hex(value), rva)


def dir64_entries(image):
    rva, size = image.directory(5)
    end = rva + size
    slots = set()
    while rva < end:
        page, block_size = image.unpack("II", rva)
        assert 8 <= block_size <= end - rva and block_size % 2 == 0
        for (entry,) in struct.iter_unpack("<H", image.read(rva + 8, block_size - 8)):
            if entry >> 12 == 10:
                slots.add(page + (entry & 0xFFF))
        rva += block_size
    return slots


def verify_references(image, base):
    aliases = {alias: count for alias, count in FONT_SLOTS.values()}
    targets = set(FONT_SLOTS) | set(aliases) | set(VIRTUALS.values()) | {CONSTRUCTOR, THUNK}
    refs = relative_references(image, targets)
    relocations = dir64_entries(image)
    decoder = make_decoder()
    for slot, (alias, count) in FONT_SLOTS.items():
        (pointer,) = image.unpack("Q", slot)
        assert pointer and not base <= pointer < base + len(image.data)
        assert image.unpack("Q", alias) == (base + slot,)
        assert alias in relocations and slot not in relocations
        only_at(image, base + slot, alias)
        only_at(image, pointer, slot)
        assert not refs[slot] and len(refs[alias]) == count
        for kind, site, mnemonic in refs[alias]:
            inst = next(decoder.disasm(image.read(site, 15), site, 1))
            assert kind == "rip" and mnemonic == "mov", (hex(site), inst.op_str)
            dest, source = inst.operands
            assert dest.type == X86_OP_REG and source.type == X86_OP_MEM
            assert source.size == 8 and source.access == CS_AC_READ
    for slot, target in VIRTUALS.items():
        assert image.unpack("Q", slot) == (base + target,)
        assert slot in relocations
        only_at(image, base + target, slot)
    assert refs[CONSTRUCTOR] == {("jmp", THUNK, "jmp")}
    assert refs[0x1DAA0] == {("call", 0x1DCE8, "call")}
    for target in (THUNK, 0x1DCE0, 0xE020, 0xE2B0, 0xE6F0):
        assert not refs[target], (hex(target), refs[target])
    for target in (CONSTRUCTOR, THUNK):
        only_at(image, base + target, -1)
    return refs


def replay_entry(image, base, entry, reason, stop):
    stack, stack_size = 0x680000, 0x20000
    rsp, exit_address = stack + 0xFF98, stack + 0x10000
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, len(image.data))
    cpu.mem_write(base, image.data)
    cpu.mem_map(stack, stack_size)
    cpu.mem_write(rsp, struct.pack("<Q", exit_address))
    cpu.reg_write(UC_X86_REG_RSP, rsp)
    cpu.reg_write(UC_X86_REG_RCX, base)
    cpu.reg_write(UC_X86_REG_RDX, reason)
    cpu.reg_write(UC_X86_REG_R8, 0)

    reads, writes, faults, font_calls = [], [], [], []
    first_slot, last_slot = min(FONT_SLOTS), max(FONT_SLOTS)

    def record_font_call(_cpu, address, _size, _data):
        font_calls.append(address - base)

    def record_read(cpu, _access, address, size, _value, _data):
        reads.append((cpu.reg_read(UC_X86_REG_RIP) - base, address - base, size))

    def record_write(_cpu, _access, address, size, _value, _data):
        if address < base + last_slot + 8 and address + size > base + first_slot:
            writes.append((address, size))

    def record_fault(_cpu, access, address, size, _value, _data):
        faults.append((access, address, size))
        return False

    cpu.hook_add(UC_HOOK_MEM_READ, record_read,
                 begin=base + EXTERNAL_SLOT, end=base + EXTERNAL_SLOT + 7)
    cpu.hook_add(UC_HOOK_MEM_WRITE, record_write)
    cpu.hook_add(UC_HOOK_MEM_INVALID, record_fault)
    for rva in (CONSTRUCTOR, 0x1DAA0, 0x1DCE0, 0xE2B0):
        cpu.hook_add(UC_HOOK_CODE, record_font_call, begin=base + rva, end=base + rva)
    try:
        cpu.emu_start(base + entry, exit_address, count=500000)
    except UcError as error:
        assert error.errno == UC_ERR_READ_UNMAPPED, error
    else:
        raise AssertionError("entry did not reach the missing captured memory")
    (pointer,) = image.unpack("Q", EXTERNAL_SLOT)
    assert reads == [(EXTERNAL_LOAD, EXTERNAL_SLOT, 8)], reads
    assert faults == [(UC_MEM_READ_UNMAPPED, pointer + 0x50, 4)], faults
    assert cpu.reg_read(UC_X86_REG_RIP) == base + stop
    assert not writes and not font_calls, (writes, font_calls)
    return pointer + 0x50


def verify_shared_atlas(image, base):
    context, font, device = 0x680000, 0x690000, 0x6B0000
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, len(image.data))
    cpu.mem_write(base, image.data)
    cpu.mem_map(context, 0x40000)

    def put(fmt, address, *values):
        cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(fmt, address):
        return struct.unpack("<" + fmt, cpu.mem_read(address, struct.calcsize("<" + fmt)))

    put("Q", base + 0x49EC60, font)
    put("Q", base + 0x49EC70, font)
    put("Q", context + 0x240, device)
    for start, end, register in ((0x85FA, 0x8604, UC_X86_REG_R8), (0x7E0E, 0x7E18, UC_X86_REG_RCX),
                                 (0x8B25, 0x8B2F, UC_X86_REG_RCX), (0x7DB5, 0x7DBF, UC_X86_REG_RCX)):
        cpu.emu_start(base + start, base + end, count=3)
        assert cpu.reg_read(register) == font, hex(start)

    calls = []
    active_texture, bind_texture = device + 0x100, device + 0x110
    put("Q", base + 0x4A4E70, device)
    put("Q", device + 0x60, active_texture)
    put("Q", base + 0x48D598, bind_texture)

    def record_texture_call(cpu, address, _size, _user):
        target = cpu.reg_read(UC_X86_REG_RCX)
        if address == active_texture:
            calls.append(("active", target))
        else:
            calls.append(("bind", target, cpu.reg_read(UC_X86_REG_RDX)))
        return_address = cpu.reg_read(UC_X86_REG_RSP)
        cpu.reg_write(UC_X86_REG_RIP, get("Q", return_address)[0])
        cpu.reg_write(UC_X86_REG_RSP, return_address + 8)

    for operation in (active_texture, bind_texture):
        cpu.hook_add(UC_HOOK_CODE, record_texture_call, begin=operation, end=operation)

    for start, end, renderer_reg, font_reg in (
        (0x153D5, 0x1542E, UC_X86_REG_RBX, UC_X86_REG_RDI),
        (0x127D7, 0x12835, UC_X86_REG_R13, UC_X86_REG_R12),
        (0x1CD27, 0x1CD80, UC_X86_REG_RBX, UC_X86_REG_RSI),
        (0x1D3A7, 0x1D400, UC_X86_REG_RBX, UC_X86_REG_RSI),
    ):
        name = 173
        put("I", font + 0x12890, name)
        put("I", font + 0x12894, name + 1)
        for unit, binding in ((2, 9), (4, 9), (2, name), (4, name)):
            calls.clear()
            put("I", context + 0x214, unit)
            put("II", context + 0x120, binding, 42)
            cpu.reg_write(UC_X86_REG_RSP, context + 0xF000)
            cpu.reg_write(renderer_reg, context)
            cpu.reg_write(font_reg, font)
            cpu.emu_start(base + start, base + end, count=50)
            assert cpu.reg_read(UC_X86_REG_RIP) == base + end, hex(start)
            expected = [("active", 0x84C4)] if unit != 4 else []
            if binding != name:
                expected.append(("bind", 0xDE1, name))
            assert calls == expected, (hex(start), unit, binding, calls)
            assert get("I", context + 0x214) == (4,)
            assert get("II", context + 0x120) == (name, binding if binding != name else 42)

    main, glint = 173, 174
    put("II", font + 0x12890, main, glint)
    put("B", font + 0x12994, 2)
    for start, end, register in ((0x189DC, 0x18A8E, UC_X86_REG_RDI), (0x1D345, 0x1D400, UC_X86_REG_RBX)):
        for unit, binding in ((2, 9), (4, main), (5, main), (4, glint), (5, glint)):
            calls.clear()
            put("I", context + 0x214, unit)
            put("II", context + 0x120, binding, 42)
            cpu.reg_write(UC_X86_REG_RSP, context + 0xF000)
            cpu.reg_write(UC_X86_REG_RSI, font)
            cpu.reg_write(register, context)
            cpu.emu_start(base + start, base + end, count=90)
            assert cpu.reg_read(UC_X86_REG_RIP) == base + end
            expected = [("active", 0x84C5)] if unit != 5 else []
            if binding != glint:
                expected.append(("bind", 0xDE1, glint))
            expected.extend((("active", 0x84C4), ("bind", 0xDE1, main)))
            assert calls == expected, (hex(start), unit, binding, calls)
            assert get("I", context + 0x214) == (4,)
            assert get("II", context + 0x120) == (main, glint)


def verify_atlas_lifetime(image, base):
    context, font, table = 0x680000, 0x690000, 0x6B0000
    stack, stop, imported = 0x6BE008, 0x6BF000, 0x6BF100
    empty, space, text, icon, equipment, undefined_icon, color = (
        context + offset for offset in range(0x800, 0x870, 0x10)
    )
    graphics_wrapper = context + 0x1000
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, len(image.data))
    cpu.mem_write(base, image.data)
    cpu.mem_map(context, 0x40000)

    def put(fmt, address, *values):
        cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(fmt, address):
        return struct.unpack("<" + fmt, cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def run(entry, end=None, data=0, stack_data=0):
        put("Q", stack, stop)
        put("Q", stack + 0x28, stack_data)
        put("Q", stack + 0x38, color)
        for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RCX, font),
                                (UC_X86_REG_RDX, context), (UC_X86_REG_R8, data)):
            cpu.reg_write(register, value)
        end = stop if end is None else base + end
        cpu.emu_start(base + entry, end, count=1000)
        assert cpu.reg_read(UC_X86_REG_RIP) == end, (hex(entry), hex(end - base))

    def return_from_call(cpu):
        rsp = cpu.reg_read(UC_X86_REG_RSP)
        cpu.reg_write(UC_X86_REG_RIP, get("Q", rsp)[0])
        cpu.reg_write(UC_X86_REG_RSP, rsp + 8)

    events = []
    operations = {imported: "texture", imported + 0x10: "buffer", imported + 0x20: "vertex array"}

    def delete(cpu, address, _size, _user):
        assert cpu.reg_read(UC_X86_REG_RCX) == 1
        events.append((operations[address], get("I", cpu.reg_read(UC_X86_REG_RDX))[0]))
        return_from_call(cpu)

    def initialize(cpu, _address, _size, _user):
        assert cpu.reg_read(UC_X86_REG_RCX) == font
        assert get("B", font + 0x12898) == (1,)
        events.append(("initialize",))
        return_from_call(cpu)

    def length(cpu, _address, _size, _user):
        assert cpu.reg_read(UC_X86_REG_RCX) == text
        cpu.reg_write(UC_X86_REG_RAX, 1)
        return_from_call(cpu)

    cpu.hook_add(UC_HOOK_CODE, initialize, begin=base + 0xE020, end=base + 0xE020)
    cpu.hook_add(UC_HOOK_CODE, length, begin=base + 0x464420, end=base + 0x464420)
    for address in operations:
        cpu.hook_add(UC_HOOK_CODE, delete, begin=address, end=address)
    put("Q", base + 0x48D5E8, imported)
    put("Q", base + 0x4A4E70, table)
    put("Q", table + 8, imported + 0x10)
    put("Q", table + 0x30, imported + 0x20)
    put("Q", font, base + 0x465AF0)
    cpu.mem_write(empty, b"\0")
    cpu.mem_write(space, b" \0")
    cpu.mem_write(text, b"A\0")
    cpu.mem_write(icon, b";\0")
    cpu.mem_write(equipment, b"\x05\0")
    cpu.mem_write(undefined_icon, b"#\0")
    put("I", color, 0xffffffff)

    def check_first_use(entry, end, font_type, initializes, *, data=0, stack_data=0):
        put("B", font + 0x12994, font_type)
        for initialized in (0, 1):
            put("B", font + 0x12898, initialized)
            events.clear()
            run(entry, end, data, stack_data)
            expected = [("initialize",)] if initializes and not initialized else []
            assert events == expected, (hex(entry), hex(end), initialized, events)
            assert get("B", font + 0x12898) == (int(initialized or initializes),)

    for data, end in ((0, 0x15676), (empty, 0x15676), (text, 0x14445), (space, 0x14445)):
        check_first_use(0x143D0, end, 0, True, data=data)

    put("B", context + 0x12C, 1)
    for data, end, initializes in ((0, 0x19E2B, False), (empty, 0x19E2B, False),
                                  (text, 0x1965E, True), (space, 0x1965E, True)):
        check_first_use(0x195A0, end, 0, initializes, data=data)
    # A full queue rejects the fragment after the font has initialized.
    put("2Q", font + 0x128D0, 0, 9999 * 64)
    check_first_use(0x195A0, 0x19E26, 0, True, data=text)
    put("B", context + 0x12C, 0)
    check_first_use(0x195A0, 0x14445, 0, True, data=text)
    check_first_use(0x195A0, 0x19E2B, 0, False, data=empty)

    for data, end in ((space, 0x12A6D), (icon, 0xF324), (undefined_icon, 0xF324)):
        check_first_use(0xF270, end, 1, True, data=data)

    for glint in (0.0, 1.0):
        put("f", font + 0x129A4, glint)
        for data, end in ((empty, 0x193DC), (equipment, 0x19327)):
            check_first_use(0x192A0, end, 2, True, data=data, stack_data=color)

    for associated in (0, 1):
        put("B", font + 0x128A8, associated)
        check_first_use(0x19EA0, 0x19F24 if associated else 0x1A100, 0, associated, stack_data=text)
        check_first_use(0x1A120, 0x1A1D9 if associated else 0x1A858, 2, associated, stack_data=equipment)
    for stack_data in (0, empty):
        check_first_use(0x19EA0, 0x1A100, 0, False, stack_data=stack_data)
    check_first_use(0x1A120, 0x1A858, 2, False, stack_data=empty)

    buffer_order = (0x128E8, 0x12938, 0x128AC, 0x128B0, 0x128B4, 0x128B8,
                    0x128BC, 0x128C0, 0x128C4, 0x128C8, 0x128CC, 0x12990)
    buffer_deletes = [("vertex array" if slot in (0x128B8, 0x128C4) else "buffer", index)
                      for index, slot in enumerate(buffer_order, 1)]
    put("B", font + 0x12994, 2)
    for graphics in (0, graphics_wrapper):
        put("2IB", font + 0x12890, 173, 174, 1)
        put("Q", font + 0x128A0, graphics)
        put("B", font + 0x128A8, 1)
        for index, slot in enumerate(buffer_order, 1):
            put("I", font + slot, index)
        events.clear()
        run(0xE2B0)
        assert events == [("texture", 173)] + (buffer_deletes if graphics else [])
        assert get("2IB", font + 0x12890) == (0, 174, 1)
        assert get("QB", font + 0x128A0) == (graphics, 1)
        for index, slot in enumerate(buffer_order, 1):
            assert get("I", font + slot) == (0 if graphics else index,)
        events.clear()
        put("Q", font + 0x128A0, graphics_wrapper)
        run(0xE2B0)
        assert events == [("texture", 0)] + ([] if graphics else buffer_deletes)
        assert get("2IB", font + 0x12890) == (0, 174, 1)
        assert all(get("I", font + slot) == (0,) for slot in buffer_order)
        assert get("QB", font + 0x128A0) == (graphics_wrapper, 1)
        events.clear()
        run(0x1A120, 0x1A1D9, stack_data=equipment)
        assert not events and get("B", font + 0x12898) == (1,)

    def verify_cache_cleanup():
        cache_layouts = (
            (0x30, 0x18, 0x465A68, 0xEA00, ("buffer",)),
            (0x08, 0x20, 0x465A48, 0xE9A0, ("buffer", "buffer", "buffer", "vertex array")),
        )
        payload_fields = {}
        load_factor = 0x3F800000  # 1.0, as initialized by the constructor.

        def record_payload_delete(cpu, address, _size, _user):
            payload = cpu.reg_read(UC_X86_REG_RCX)
            assert get("Q", payload_fields[payload]) == (0,)
            events.append(("delete payload", address - base, payload))

        def record_free(cpu, _address, _size, _user):
            events.append(("free", cpu.reg_read(UC_X86_REG_RCX)))
            return_from_call(cpu)

        cpu.hook_add(UC_HOOK_CODE, record_free, begin=base + 0x4226E0, end=base + 0x4226E0)
        for _, _, vtable, callback, _ in cache_layouts:
            assert image.unpack("Q", vtable + 8) == (base + callback,)
            cpu.hook_add(UC_HOOK_CODE, record_payload_delete, begin=base + callback, end=base + callback)

        retained = {}
        for index, cache_offset in enumerate((0x58, 0x80)):
            header = font + cache_offset
            buckets = context + 0x4000 + index * 0x100
            node = buckets + 0x40
            retained[header] = (buckets, 1, node, 1, load_factor)
            retained[buckets] = (header + 0x10,)
            retained[node] = (0,)
        for address, values in retained.items():
            put(f"{len(values)}Q", address, *values)

        # Swapping the counts covers both the four-at-a-time loop and its short tail for each cache.
        for bucket_counts in ((7, 3), (3, 7)):
            put("Q", font + 0x128A0, 0)
            put("I", font + 0x12890, 175)
            payload_fields.clear()
            expected_events = []
            expected_fields = retained.copy()
            for index, (cache_offset, payload_offset, vtable, callback, deletion_kinds) in enumerate(cache_layouts):
                header = font + cache_offset
                buckets = context + 0x2000 + index * 0x1000
                count = bucket_counts[index]
                nodes = tuple(buckets + 0x100 + i * 0x40 for i in range(count))
                guard_before, guard_after = 0x1122334455667788, 0x8877665544332211
                bucket_heads = (header + 0x10, *nodes[:-1])
                put(f"{count + 2}Q", buckets - 8, guard_before, *bucket_heads, guard_after)
                put("5Q", header, buckets, count, nodes[0], len(nodes), load_factor)
                expected_fields[header] = (buckets, count, 0, 0, load_factor)
                expected_fields[buckets - 8] = (guard_before,) + (0,) * count + (guard_after,)
                for node_index, (node, next_node) in enumerate(zip(nodes, (*nodes[1:], 0), strict=True)):
                    payload = node + 0x400 if node_index in (0, count - 1) else 0
                    put("Q", node, next_node)
                    put("Q", node + payload_offset, payload)
                    expected_fields[node + payload_offset] = (0,)
                    if payload:
                        payload_fields[payload] = node + payload_offset
                        name_start = 200 + index * 100 + node_index * 10
                        names = tuple(range(name_start, name_start + len(deletion_kinds)))
                        put("2Q", payload, base + vtable, graphics_wrapper)
                        put(f"{len(names)}I", payload + 0x10, *names)
                        expected_events.extend((("delete payload", callback, payload),
                                                *zip(deletion_kinds, names, strict=True), ("free", payload)))
                    expected_events.append(("free", node))

            for texture in (175, 0):
                events.clear()
                run(0xE2B0)
                assert events == expected_events + [("texture", texture)], (bucket_counts, events)
                assert get("I", font + 0x12890) == (0,)
                for address, values in expected_fields.items():
                    assert get(f"{len(values)}Q", address) == values, (bucket_counts, hex(address))
                expected_events.clear()

    verify_cache_cleanup()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    reference_sets = []
    for path in args.images:
        image = Image(path)
        base = load_base(image)
        reference_sets.append(verify_references(image, base))
        verify_shared_atlas(image, base)
        verify_atlas_lifetime(image, base)
        (callbacks,) = image.unpack("Q", image.directory(9)[0] + 0x18)
        assert image.entry == ENTRY and image.unpack("Q", callbacks - base) == (base + TLS_CALLBACK,)
        pe_fault = replay_entry(image, base, ENTRY, 1, ATTACH_STOP)
        tls_fault = replay_entry(image, base, TLS_CALLBACK, 1, ATTACH_STOP)
        detach_fault = replay_entry(image, base, ENTRY, 0, DETACH_STOP)
        assert pe_fault == tls_fault == detach_fault
        print(f"{path}: PE and TLS attach stopped at RVA {ATTACH_STOP:#x}, "
              f"PE detach at RVA {DETACH_STOP:#x}, read {pe_fault:#x}. "
              "0 font lifecycle calls or writes to the four font slots. "
              "All 12 type-0, four type-1 and 10 type-2 texture binding cases matched.")
        print("  Atlas initialization matched in 18 screen and seven world cases, each cold and warm.")
        print("  Both graphics-wrapper cleanup paths and repeat cleanup matched.")
        print("  Both nonempty CPU caches matched callback and free order, bucket reset, and repeat cleanup.")
    assert reference_sets[0] == reference_sets[1]
    print("Both captures match the audited font slot, constructor, and destructor references.")


if __name__ == "__main__":
    main()
