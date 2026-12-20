"""Read the constructor directory and primary virtual tables from a DripLite capture."""

import argparse
from dataclasses import dataclass
from pathlib import Path

from capstone.x86_const import X86_OP_IMM, X86_OP_MEM, X86_OP_REG, X86_REG_RIP, X86_REG_RSI, X86_REG_RSP

from image_index import Image, make_decoder, references


DIRECTORY = 0x3DB00
DIRECTORY_COPY = 0x4F850
DIRECTORY_DESTROY = 0x3E140
ALLOCATE = 0x422600
PHASE_APPEND = {0x49210: 1, 0x4A820: 2, 0x4C3A0: 6, 0x4CC90: 5, 0x4D800: 3, 0x4DD40: 7}
CATEGORY_NAMES = {0: "Combat", 1: "Visual", 2: "Movement", 3: "Utility"}


@dataclass(frozen=True)
class Module:
    ordinal: int
    allocation: int
    constructor: int
    store: int
    slot: int
    accessor: int
    table_store: int
    table: int
    slots: tuple
    phases: tuple
    object_location: str
    category: int
    hud_listed: bool


def decode_function(image, address):
    function = image.function_at(address)
    if function is None or function.start != address:
        raise ValueError(f"no function begins at {address:#x}")
    return list(make_decoder().disasm(image.read(address, function.end - address), address))


def immediate(instruction, mnemonic, register=None):
    if instruction.mnemonic != mnemonic or instruction.operands[-1].type != X86_OP_IMM:
        return None
    if register and not (instruction.operands[0].type == X86_OP_REG and
                         instruction.reg_name(instruction.operands[0].reg) == register):
        return None
    return instruction.operands[-1].imm


def rip_target(instruction):
    return next((target for kind, target in references(instruction) if kind == "rip"), None)


def load_base(image):
    section = next(section for section in image.sections if section.name == ".tls")
    rva, _ = image.directory(9)
    (address,) = image.unpack("Q", rva)
    return address - section.start


def vtable(image, base, instructions):
    # These constructors first install the common base table. The last store
    # to [rsi] selects the derived table, directly or with an RTTI header skip.
    resolved = None
    for index, store in enumerate(instructions):
        if store.mnemonic != "mov" or store.op_str != "qword ptr [rsi], rax":
            continue
        source = instructions[index - 1]
        table = None
        if source.mnemonic == "lea" and source.reg_name(source.operands[0].reg) == "rax":
            table = rip_target(source)
        elif immediate(source, "add", "rax") == 0x10:
            source = instructions[index - 2]
            pointer = rip_target(source) if source.mnemonic == "mov" else None
            if pointer is not None and source.reg_name(source.operands[0].reg) == "rax":
                (value,) = image.unpack("Q", pointer)
                table = value - base + 0x10
        if table is None:
            raise ValueError(f"unresolved table store at {store.address:#x}")
        resolved = store.address, table
    if resolved is None:
        raise ValueError(f"no primary table store in {instructions[0].address:#x}")
    return resolved


def stack_offset(operand):
    if operand.type == X86_OP_MEM and operand.mem.base == X86_REG_RSP and not operand.mem.index:
        return operand.mem.disp
    return None


def constructor_phases(instructions):
    found = []
    for index, call in enumerate(instructions):
        count = PHASE_APPEND.get(immediate(call, "call"))
        if count is None:
            continue
        start = index - 1
        while start >= 0 and instructions[start].mnemonic != "call":
            start -= 1
        literals, addresses, stack_pointers = {}, {}, {}
        for inst in instructions[start + 1:index]:
            if inst.mnemonic not in ("lea", "mov"):
                continue
            dest, source = inst.operands
            dest_off = stack_offset(dest)
            if inst.mnemonic == "lea":
                addresses[dest.reg] = stack_offset(source)
            elif dest.type == X86_OP_REG:
                addresses.pop(dest.reg, None)
            elif dest_off is not None:
                if source.type == X86_OP_IMM and dest.size == 4:
                    literals[dest_off] = source.imm
                elif source.type == X86_OP_REG and dest.size == 8:
                    stack_pointers[dest_off] = addresses.get(source.reg)

        registers = {call.reg_name(reg): offset for reg, offset in addresses.items()}
        pointers = [registers.get(name) for name in ("rdx", "r8", "r9")][:count]
        pointers += [stack_pointers.get(0x20 + arg * 8) for arg in range(max(0, count - 3))]
        phases = tuple(literals.get(offset) for offset in pointers)
        if any(phase is None or not 0 <= phase < 19 for phase in phases):
            raise ValueError(f"unresolved stage arguments at {call.address:#x}")
        found.append((call.address, phases))
    return tuple(found)


def constructor_catalog_fields(instructions):
    category = None
    hud_listed = None
    for instruction in instructions:
        value = immediate(instruction, "mov")
        if value is None:
            continue
        dest = instruction.operands[0]
        if dest.type != X86_OP_MEM or dest.mem.base != X86_REG_RSI or dest.mem.index:
            continue
        field = dest.mem.disp, dest.size
        if field == (0x88, 8):
            category = value & 0xffffffff
        elif field == (0x84, 2):
            # The shared initialization writes the enabled and HUD bytes together.
            hud_listed = (value >> 8) & 0xff
        elif field == (0x85, 1):
            hud_listed = value

    if category not in CATEGORY_NAMES or hud_listed not in (0, 1):
        raise ValueError(f"unresolved catalog fields in {instructions[0].address:#x}")
    return category, bool(hud_listed)


def check_teardown(image, modules):
    slots = {module.slot for module in modules}
    instructions = decode_function(image, DIRECTORY_DESTROY)
    cleared = [rip_target(inst) for inst in instructions
               if immediate(inst, "mov") == 0 and rip_target(inst) in slots]
    if cleared != [module.slot for module in modules]:
        raise ValueError("the directory teardown does not clear the indexed slots in order")


def collect(image):
    base = load_base(image)
    text_section = next(section for section in image.sections if section.name == ".text")
    instructions = decode_function(image, DIRECTORY)
    modules = []
    for index, call in enumerate(instructions):
        target = immediate(call, "call")
        if target == DIRECTORY_COPY:
            count = immediate(instructions[index - 1], "mov", "r9d")
            if count != len(modules):
                raise ValueError(f"directory length {count} disagrees with {len(modules)} entries")
            check_teardown(image, modules)
            return modules
        if target != ALLOCATE:
            continue

        size = immediate(instructions[index - 1], "mov", "ecx")
        keep, first_arg, ctor, store, stack = instructions[index + 1:index + 6]
        constructor = immediate(ctor, "call")
        slot = rip_target(store)
        expected_slot = 0x49ECB0 + len(modules) * 8
        if (size is None or keep.op_str != "rsi, rax" or first_arg.op_str != "rcx, rax" or
                constructor is None or store.mnemonic != "mov" or slot != expected_slot or
                not store.op_str.endswith(", rsi") or not stack.op_str.endswith(", rsi") or
                stack.operands[0].mem.disp != 0x20 + len(modules) * 8):
            raise ValueError(f"unexpected constructor dispatch after {call.address:#x}")

        accessor = 0x3E4B0 + 0x10 * len(modules)
        reader, ret = list(make_decoder().disasm(image.read(accessor, 8), accessor))
        if (rip_target(reader) != slot or reader.mnemonic != "mov" or
                reader.operands[1].mem.base != X86_REG_RIP or ret.mnemonic != "ret"):
            raise ValueError(f"accessor at {accessor:#x} does not read {slot:#x}")

        constructor_code = decode_function(image, constructor)
        table_store, table = vtable(image, base, constructor_code)
        slots = tuple(target - base for target in image.unpack("16Q", table))
        if not all(target in text_section for target in slots):
            raise ValueError(f"table at {table:#x} has unexpected virtual destinations")

        (object_address,) = image.unpack("Q", slot)
        location = ("null" if object_address == 0 else
                    "image" if base <= object_address < base + len(image.data) else "external")
        category, hud_listed = constructor_catalog_fields(constructor_code)
        modules.append(Module(len(modules) + 1, size, constructor, store.address,
                              slot, accessor, table_store, table, slots,
                              constructor_phases(constructor_code), location, category, hud_listed))
    raise ValueError("missing final directory copy")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--against", type=Path, help="compare another capture's normalized directory")
    args = parser.parse_args()
    try:
        modules = collect(Image(args.image))
        if args.against:
            other = collect(Image(args.against))
            if modules != other:
                changed = [a.ordinal for a, b in zip(modules, other) if a != b]
                raise ValueError(f"module directory difference: counts {len(modules)}/{len(other)}, rows {changed}")
            print(f"{len(modules)} matching module entries")
    except ValueError as error:
        parser.exit(1, f"{error}\n")
    print(" #  size   ctor     store    singleton read     table    +08      +20      +28      +38      +68      object    category  HUD  registrations")
    for module in modules:
        slots = " ".join(f"{module.slots[index]:#08x}" for index in (1, 4, 5, 7, 13))
        phases = " ".join(f"{site:#x}=" + ",".join(map(str, ids)) for site, ids in module.phases)
        category = CATEGORY_NAMES[module.category]
        print(f"{module.ordinal:2} {module.allocation:#06x} {module.constructor:#08x} "
              f"{module.store:#08x} {module.slot:#08x}  {module.accessor:#08x} "
              f"{module.table:#08x} {slots} {module.object_location:9} {category:9} "
              f"{int(module.hud_listed):3}  {phases}")


if __name__ == "__main__":
    main()
