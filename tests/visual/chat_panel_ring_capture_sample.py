"""Trace the four chat ring endpoints back to their captured wrapper."""

import argparse
from pathlib import Path
import re
import struct
import sys

from capstone import CS_AC_READ, CS_AC_WRITE
from capstone.x86_const import X86_INS_LEA, X86_OP_MEM
from unicorn import (
    UC_ARCH_X86, UC_ERR_READ_UNMAPPED, UC_HOOK_CODE, UC_HOOK_MEM_INVALID,
    UC_MEM_READ_UNMAPPED, UC_MODE_64, Uc, UcError,
)
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R15, UC_X86_REG_RAX,
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from image_index import Image, make_decoder
from module_index import load_base


def verify_ring_addressing(image):
    # Search for the cursor literal as a memory displacement rather than a
    # pointer reference, so an alternative base register is also considered.
    expected = {
        0x10208: {
            (0x29292, CS_AC_READ), (0x292D9, CS_AC_WRITE),
            (0x2967B, CS_AC_READ), (0x296C2, CS_AC_WRITE),
            (0x38E26, CS_AC_READ), (0x38E75, CS_AC_WRITE),
        },
        0x1020C: {(address, CS_AC_READ) for address in (0x2929E, 0x29687, 0x38E32)},
    }
    references = {offset: set() for offset in expected}
    strides = set()
    decoder = make_decoder()
    shift_left_ten = re.compile(rb"[\x48-\x4f]\xc1[\xe0-\xe7]\x0a")
    for section in image.sections:
        if not section.characteristics & 0x20000000:
            continue
        code = image.read(section.start, section.size)
        for offset in references:
            for match in re.finditer(re.escape(struct.pack("<I", offset)), code):
                field = match.start()
                address = section.start + field
                function = image.function_at(address) if section.name == ".text" else None
                if function:
                    instructions = decoder.disasm(image.read(function.start, address - function.start + 15),
                                                  function.start)
                else:
                    instructions = (next(decoder.disasm(code[start:start + 15], section.start + start, 1), None)
                                    for start in range(max(0, field - 11), field))
                for instruction in instructions:
                    if (instruction is None or not instruction.id or instruction.disp_size != 4
                            or instruction.address + instruction.disp_offset != address):
                        continue
                    for operand in instruction.operands:
                        if operand.type == X86_OP_MEM and operand.mem.disp == offset and operand.size == 4:
                            references[offset].add((instruction.address, operand.access))
        # These endpoints calculate 0x408 × slot by shifting by ten then adding slot × 8.
        for match in shift_left_ten.finditer(code):
            start = match.start()
            instructions = list(decoder.disasm(code[start:start + 17], section.start + start, 2))
            if len(instructions) != 2 or instructions[1].id != X86_INS_LEA:
                continue
            shift, add = instructions
            operand = add.operands[1]
            if (operand.type == X86_OP_MEM and operand.mem.scale == 8 and not operand.mem.disp
                    and operand.mem.base == shift.operands[0].reg):
                strides.add(shift.address)
    assert references == expected, references
    assert strides == {0x5CE6, 0x292AD, 0x29696, 0x38E3F}, strides


def verify_wrapper_reads(image):
    base = load_base(image)
    assert image.unpack("Q", 0x465670) == (base + 0x49EC38,)
    wrapper, = image.unpack("Q", 0x49EC38)
    assert wrapper and not base <= wrapper < base + len(image.data)
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, len(image.data))
    cpu.mem_write(base, image.data)
    fixture = 0x2000000
    cpu.mem_map(fixture, 0x3000)
    rsp, name, text, copy_stub, stop = (fixture + offset for offset in (0x800, 0x1000, 0x1100, 0x1200, 0x2000))
    payload = b"Fixture"
    cpu.mem_write(name + 0x10, struct.pack("<Q", text))
    cpu.mem_write(text, payload + b"\0")
    context = cpu.context_save()
    faults = []

    def stub(address, handler):
        cpu.mem_write(address, b"\xc3")
        cpu.hook_add(UC_HOOK_CODE, handler, begin=address, end=address)

    def copy(uc, *_):
        target, size, source, count = (uc.reg_read(reg) for reg in
                                       (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        assert (size, source, count) == (0x100, text, len(payload))
        uc.mem_write(target, payload + b"\0")
        uc.reg_write(UC_X86_REG_RAX, 0)

    def record_fault(uc, access, address, size, *_):
        faults.append((uc.reg_read(UC_X86_REG_RIP) - base, access, address, size))
        return False

    cpu.mem_write(base + 0x49E568, struct.pack("<Q", copy_stub))
    stub(copy_stub, copy)
    stub(base + 0x464420, lambda uc, *_: uc.reg_write(UC_X86_REG_RAX, len(payload)))
    cpu.hook_add(UC_HOOK_MEM_INVALID, record_fault)
    for entry, site in ((0x5C15, 0x5C1F), (0x29274, 0x29287), (0x2965D, 0x29670), (0x38D61, 0x38E23)):
        faults.clear()
        cpu.context_restore(context)
        cpu.reg_write(UC_X86_REG_RSP, rsp)
        cpu.reg_write(UC_X86_REG_R15, name)
        cpu.reg_write(UC_X86_REG_RSI, text)
        try:
            cpu.emu_start(base + entry, stop, count=1000)
        except UcError as error:
            assert error.errno == UC_ERR_READ_UNMAPPED, error
        else:
            raise AssertionError(f"RVA {entry:#x} did not read the captured wrapper")
        assert faults == [(site, UC_MEM_READ_UNMAPPED, wrapper, 8)], faults
    return wrapper


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    for path in parser.parse_args().images:
        image = Image(path)
        verify_ring_addressing(image)
        wrapper = verify_wrapper_reads(image)
        print(f"{path}: four slot-address builders, nine reverse cursor accesses, "
              f"and four captured reads of {wrapper:#x} verified")


if __name__ == "__main__":
    main()
