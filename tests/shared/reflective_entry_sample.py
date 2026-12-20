"""Replay the delivery's raw-file entry_point entirely inside Unicorn.

No Windows process is opened and no DLL or launcher is executed by Windows.
The PEB, kernel exports, imported function results and PE-entry return values
are synthetic. The original copy loops are bulk-copied to keep the 27 MB replay
short; API lookup, import walks, relocation walks and entry calls execute as-is.
"""

import argparse
from collections import Counter
import json
from pathlib import Path
import struct
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.x86_const import (
    UC_X86_REG_GS_BASE, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_R8, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from crk_archive import payload, read_archive


ENTRY, END, XOR = 0x38440, 0x38C9D, 0x4DEC7324
RAW, DESTINATION = 0x100000000, 0x300000000
STACK, GS, KERNEL, RETURN = 0x60000000, 0x61000000, 0x70000000, 0x72000000
PARAMETER = GS + 0x5000
MASK = 0xffffffffffffffff


def unpack(data, fmt, offset):
    return struct.unpack_from("<" + fmt, data, offset)


class FileImage:
    def __init__(self, data):
        self.data = data
        self.pe, = unpack(data, "I", 0x3c)
        self.optional = self.pe + 24
        self.entry, = unpack(data, "I", self.optional + 16)
        self.preferred, = unpack(data, "Q", self.optional + 24)
        self.size, self.headers = unpack(data, "II", self.optional + 56)
        count, = unpack(data, "H", self.pe + 6)
        optional_size, = unpack(data, "H", self.pe + 20)
        self.sections = [unpack(data, "8sIIII", self.optional + optional_size + i * 40)
                         for i in range(count)]

    def offset(self, rva):
        for _, virtual_size, start, raw_size, raw_start in self.sections:
            if start <= rva < start + min(virtual_size, raw_size):
                return raw_start + rva - start
        raise ValueError(f"RVA {rva:#x} is not file-backed")

    def mapped(self):
        result = bytearray(self.size)
        result[:self.headers] = self.data[:self.headers]
        for _, _, start, size, offset in self.sections:
            result[start:start + size] = self.data[offset:offset + size]
        return result

    def directory(self, number):
        return unpack(self.data, "II", self.optional + 112 + number * 8)


def name_hash(data):
    value = 0
    for byte in data:
        value = (((value << 19) | (value >> 13)) + byte) & 0xffffffff
    return value


def replay(image, destination, stub_returns):
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    for start, size in ((RAW, (len(image.data) + 4095) & ~4095),
                        (destination, image.size), (STACK, 0x20000),
                        (GS, 0x10000), (KERNEL, 0x10000), (RETURN, 0x1000)):
        cpu.mem_map(start, size)
    cpu.mem_write(RAW, image.data)
    rsp = STACK + 0x10008
    cpu.mem_write(rsp, struct.pack("<Q", RETURN))
    cpu.reg_write(UC_X86_REG_RSP, rsp)
    cpu.reg_write(UC_X86_REG_RCX, PARAMETER)
    cpu.reg_write(UC_X86_REG_GS_BASE, GS)

    def put(address, fmt, *values):
        cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(address, fmt="Q"):
        return struct.unpack("<" + fmt, cpu.mem_read(address, struct.calcsize("<" + fmt)))[0]

    def string(address):
        result = bytearray()
        for _ in range(512):
            byte = get(address + len(result), "B")
            if byte == 0:
                return result.decode("ascii")
            result.append(byte)
        raise AssertionError("unterminated API name")

    # This layout is the exact set of PEB/LDR offsets read by entry_point.
    put(GS + 0x60, "Q", GS + 0x1000)
    put(GS + 0x1018, "Q", GS + 0x2000)
    put(GS + 0x2020, "Q", GS + 0x3000)
    put(GS + 0x3020, "Q", KERNEL)
    kernel_name = "kernel32.dll".encode("utf-16le")
    put(GS + 0x3048, "H", len(kernel_name))
    put(GS + 0x3050, "Q", GS + 0x4000)
    cpu.mem_write(GS + 0x4000, kernel_name)
    assert name_hash(kernel_name.upper()) == 0x6A4ABC5B
    put(KERNEL + 0x3c, "I", 0x80)
    put(KERNEL + 0x108, "I", 0x1000)
    put(KERNEL + 0x1010, "6I", 1, 2, 2, 0x1300, 0x1100, 0x1200)
    for i, name in enumerate(("GetModuleHandleA", "GetProcAddress")):
        put(KERNEL + 0x1100 + i * 4, "I", 0x1400 + i * 0x40)
        put(KERNEL + 0x1200 + i * 2, "H", i)
        put(KERNEL + 0x1300 + i * 4, "I", 0x2000 + i * 0x10)
        cpu.mem_write(KERNEL + 0x1400 + i * 0x40, name.encode() + b"\0")
    assert name_hash(b"GetModuleHandleA") == 0xD3324904
    assert name_hash(b"GetProcAddress") == 0x7C0DFCAA
    put(PARAMETER, "3Q", 0x1122334455667788, destination ^ XOR, 0x8877665544332211)

    module_names, imports, copies, calls, parameter_reads = {}, [], [], [], []
    raw_delta = image.offset(ENTRY) - ENTRY

    def raw(rva):
        return RAW + raw_delta + rva

    def finish(result):
        stack = cpu.reg_read(UC_X86_REG_RSP)
        cpu.reg_write(UC_X86_REG_RAX, result)
        cpu.reg_write(UC_X86_REG_RIP, get(stack))
        cpu.reg_write(UC_X86_REG_RSP, stack + 8)

    def module(_cpu, _address, _size, _user):
        name = string(cpu.reg_read(UC_X86_REG_RCX))
        handle = KERNEL + 0x100000 + len(module_names) * 0x10000
        module_names[handle] = name
        finish(handle)

    def proc(_cpu, _address, _size, _user):
        handle = cpu.reg_read(UC_X86_REG_RCX)
        name = string(cpu.reg_read(UC_X86_REG_RDX))
        result = KERNEL + 0x200000 + len(imports) * 0x10
        imports.append((module_names[handle], name, result))
        finish(result)

    def entry(_cpu, _address, _size, _user):
        calls.append((cpu.reg_read(UC_X86_REG_RCX), cpu.reg_read(UC_X86_REG_RDX),
                      cpu.reg_read(UC_X86_REG_R8)))
        finish(stub_returns[len(calls) - 1])

    def copy(_cpu, address, _size, _user):
        stack = cpu.reg_read(UC_X86_REG_RSP)
        if address == raw(0x3879D):
            source_slot, target_slot, size_slot = 0x50, 0x28, 0x30
        else:
            source_slot, target_slot, size_slot = 0x28, 0x50, 0x58
        source, target, size = (get(stack + slot) for slot in (source_slot, target_slot, size_slot))
        if size:
            cpu.mem_write(target, bytes(cpu.mem_read(source, size)))
        copies.append((source - RAW, target - destination, size))
        put(stack + source_slot, "Q", source + size)
        put(stack + target_slot, "Q", target + size)
        put(stack + size_slot, "Q", 0)

    cpu.hook_add(UC_HOOK_CODE, module, begin=KERNEL + 0x2000, end=KERNEL + 0x2000)
    cpu.hook_add(UC_HOOK_CODE, proc, begin=KERNEL + 0x2010, end=KERNEL + 0x2010)
    cpu.hook_add(UC_HOOK_CODE, entry, begin=destination + image.entry, end=destination + image.entry)
    for rva in (0x3879D, 0x3885F):
        cpu.hook_add(UC_HOOK_CODE, copy, begin=raw(rva), end=raw(rva))
    cpu.hook_add(UC_HOOK_MEM_READ,
                 lambda _cpu, _access, address, size, *_: parameter_reads.append((address - PARAMETER, size)),
                 begin=PARAMETER, end=PARAMETER + 23)
    cpu.emu_start(raw(ENTRY), RETURN, count=6000000)
    assert cpu.reg_read(UC_X86_REG_RIP) == RETURN
    assert cpu.reg_read(UC_X86_REG_RAX) == 0
    assert calls == [(destination, 1, PARAMETER), (destination, 0, PARAMETER)]
    assert parameter_reads == [(8, 8)]
    assert copies == [(0, 0, image.headers)] + [(offset, start, size)
                                               for _, _, start, size, offset in image.sections]

    # Independently build the expected mapped image from the PE section table,
    # then apply captured API results and relocations. Compare every image byte.
    expected = image.mapped()
    import_rva, _ = image.directory(1)
    index = 0
    while True:
        original, _, _, name_rva, iat = unpack(expected, "5I", import_rva)
        if not name_rva:
            break
        module_name = expected[name_rva:expected.index(0, name_rva)].decode()
        slot = 0
        while unpack(expected, "Q", iat + slot * 8)[0]:
            name_ptr, = unpack(expected, "Q", iat + slot * 8)
            assert not (unpack(expected, "Q", original + slot * 8)[0] >> 63), "ordinal fixture required"
            function_name = expected[name_ptr + 2:expected.index(0, name_ptr + 2)].decode()
            imported_module, imported_function, result = imports[index]
            assert (imported_module, imported_function) == (module_name, function_name)
            struct.pack_into("<Q", expected, iat + slot * 8, result)
            index += 1
            slot += 1
        import_rva += 20
    assert index == len(imports)
    relocation, length = image.directory(5)
    end = relocation + length
    relocations = Counter()
    while relocation < end:
        page, size = unpack(expected, "II", relocation)
        if not size:
            break
        assert size >= 8 and relocation + size <= end
        for offset in range(relocation + 8, relocation + size, 2):
            value, = unpack(expected, "H", offset)
            kind, target = value >> 12, page + (value & 0xfff)
            relocations[kind] += 1
            if kind == 0:
                continue
            width, shift = {10: (8, 0), 3: (4, 0), 1: (2, 16), 2: (2, 0)}[kind]
            old = int.from_bytes(expected[target:target + width], "little")
            changed = (old + ((destination - image.preferred) >> shift)) & ((1 << (8 * width)) - 1)
            expected[target:target + width] = changed.to_bytes(width, "little")
        relocation += size
    actual = bytes(cpu.mem_read(destination, image.size))
    assert actual == expected, next((hex(i), a, b) for i, (a, b) in enumerate(zip(actual, expected)) if a != b)
    return dict(destination=hex(destination), copied_sections=len(image.sections),
                copied_bytes=sum(size for _, _, size in copies), modules=list(module_names.values()),
                imports=len(imports), relocations=dict(relocations), parameter_reads=parameter_reads,
                pe_calls=[dict(base=hex(base), reason=reason, parameter=hex(parameter))
                          for base, reason, parameter in calls], pe_stub_returns=stub_returns,
                full_mapped_image_equal=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    data, metadata, entries = read_archive(args.archive)
    source = payload(data, metadata, next(e for e in entries if e["name"] == "session_nice/packed_dll.bin"))
    image = FileImage(source)
    loader = source[image.offset(ENTRY):image.offset(END - 1) + 1]
    assert len(loader) == END - ENTRY
    report = dict(archive=str(args.archive), raw_entry_offset=hex(image.offset(ENTRY)),
                  pe_entry=hex(image.entry), captures=[], replays=[])
    for path in args.images:
        capture = path.read_bytes()
        assert capture[ENTRY:END] == loader, f"entry bytes differ: {path}"
        assert capture[ENTRY - 16:ENTRY] == source[image.offset(ENTRY - 16):image.offset(ENTRY)]
        report["captures"].append(dict(path=str(path), entry_bytes_equal=True, bytes=len(loader)))
    for index, returns in enumerate(((1, 1), (0, 0), (0xffffffffffffffff, 0x12345678))):
        result = replay(image, DESTINATION + index * 0x10000000, returns)
        report["replays"].append(result)
        print(f"raw entry replay {index + 1}: {result['copied_sections']} sections, "
              f"{result['imports']} imports, relocations={result['relocations']}; "
              f"parameter +8 only; PE reasons 1 then 0; entire mapped image matches")
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print("Both original captures have the delivery's exact reflective entry bytes.")


if __name__ == "__main__":
    main()
