"""Verify the association slot audit against two original captures."""

import argparse
from collections import defaultdict
import struct

from capstone import CS_AC_READ, CS_AC_WRITE
from capstone.x86_const import X86_OP_MEM

from image_index import Image, make_decoder, references
from module_index import load_base


ACCESSOR = 0x3E750
SINGLETON = 0x49EE00
DIRECTORY_COPY = 0x3DA90
IMAGE_SCN_MEM_EXECUTE = 0x20000000
EXPECTED_REFS = {
    ACCESSOR: ("call", {
        0x4FB11, 0x4FB7B, 0x4FED0, 0x50035, 0x50287, 0x52CCB, 0x7A6FE,
        0xA8D4B, 0xB3F11, 0xBFD90, 0xC56D1, 0xC6B52, 0xCB9E4,
        0xCD098, 0xCD2CE, 0xCD3A6, 0xCD3FB, 0xCD789, 0xCE4D9,
    }),
    0x48C30: ("call", {0x3E0DC}),
    0x467918: ("rip", {0x48D4F}),
    0x46DCF0: ("rip", set()),
    0x46DD00: ("rip", set()),
    SINGLETON: ("rip", {0x3E0E1, 0x3E355, ACCESSOR}),
    DIRECTORY_COPY: ("call", {
        0x5348, 0x2E96B, 0x30C40, 0x30CF5, 0x8A626,
        0xE849B, 0xE859D, 0xE874E, 0xE884C, 0xE8A08, 0xE8AE2,
    }),
    0x49EC98: ("rip", {0x3DA70, 0x3DAAA, 0x3E11C, 0x3E146, 0x3E179}),
    0x49ECA0: ("rip", {0x3DA7C, 0x3DAB1, 0x3E14D, 0x3E180}),
    0x49ECA8: ("rip", set()),
    0x49EA48: ("rip", {
        0x5212, 0x5240, 0x53D7, 0x53FF, 0x55D5, 0x5884, 0x58B2, 0x5AF3,
        0x62BF, 0x7A2D, 0x7B98, 0x7F79, 0x8383, 0x849C, 0x88F2,
        0x8A23, 0x8CDE, 0x92EB, 0x93D1, 0x9582, 0x973F,
    }),
}

ID_OFFSETS = (0xA8, 0xA4, 0xA0, 0x9C, 0x98, 0x94)
READS = (
    ("rax", ID_OFFSETS, (0x7ADFB, 0x7AE0B, 0x7AE1B, 0x7AE2B, 0x7AE3B, 0x7AE4B)),
    ("rdx", ID_OFFSETS, (0xA95FF, 0xA9613, 0xA9627, 0xA9637, 0xA9647, 0xA9657)),
    ("rax", ID_OFFSETS, (0xB4132, 0xB4144, 0xB4156, 0xB4168, 0xB417A, 0xB418C)),
    ("rax", ID_OFFSETS, (0xBFD95, 0xBFDA0, 0xBFDAB, 0xBFDB6, 0xBFDC1, 0xBFDCC)),
    ("rcx", ID_OFFSETS, (0xC1726, 0xC1731, 0xC173C, 0xC1747, 0xC1752, 0xC175D)),
    ("rax", (0xA8, 0xA4, 0x9C, 0x98, 0x94), (0xCD431, 0xCD43C, 0xCD4E0, 0xCD4EF, 0xCD4FE)),
)
WRITES = (
    ("rax", 0xA4, (0x4FB16, 0x4FB80, 0x4FED5, 0x5003A, 0x5028C, 0x52CD0)),
    ("rdx", 0xA4, (0x50264,)),
    ("rax", 0xA0, (0xCD09D, 0xCD2D3, 0xCD3DD, 0xCD400, 0xCD42B, 0xCD78E, 0xCE4DE)),
    ("rbx", 0x9C, (0xC5901,)),
    ("rdi", 0x9C, (0xC6B6C, 0xC706E)),
    ("rax", 0x9C, (0xCB9E9,)),
)


def relative_references(image, targets):
    """Find candidate rel32 and RIP-relative references, including leaf code."""
    # A disp32 can precede up to four immediate bytes in x64 code.
    endings = {target - trailing for target in targets for trailing in range(5)}
    decoder = make_decoder()
    matched = {}
    for section in image.sections:
        if not section.characteristics & IMAGE_SCN_MEM_EXECUTE:
            continue
        stop = section.start + section.size
        for alignment in range(4):
            start = section.start + alignment
            end = stop - (stop - start) % 4
            words = memoryview(image.data)[start:end].cast("i")
            for index, displacement in enumerate(words):
                field = start + index * 4
                if field + 4 + displacement not in endings:
                    continue
                for begin in range(max(section.start, field - 11), field):
                    code = image.data[begin:min(stop, begin + 15)]
                    instruction = next(decoder.disasm(code, begin, 1), None)
                    if instruction is None:
                        continue
                    for kind, target in references(instruction):
                        if target not in targets:
                            continue
                        offset = instruction.disp_offset if kind == "rip" else instruction.imm_offset
                        size = instruction.disp_size if kind == "rip" else instruction.imm_size
                        if size == 4 and begin + offset == field:
                            matched.setdefault((target, kind, field), instruction)
    result = defaultdict(set)
    for (target, kind, _), instruction in matched.items():
        result[target].add((kind, instruction.address, instruction.mnemonic))
    return result


def verify_operand(image, decoder, address, operand_index, base, offset, width):
    instruction = next(decoder.disasm(image.read(address, 15), address, 1))
    operand = instruction.operands[operand_index]
    required_access = CS_AC_READ if operand_index else CS_AC_WRITE
    if (operand.type != X86_OP_MEM or operand.mem.index or operand.size != width or
            instruction.reg_name(operand.mem.base) != base or operand.mem.disp != offset or
            not operand.access & required_access):
        raise ValueError(f"unexpected memory operand at {address:#x}: {instruction.op_str}")


def verify(image):
    singleton_slots = set(range(0x49ECB0, 0x49EE10, 8))
    hits = relative_references(image, EXPECTED_REFS.keys() | singleton_slots)
    for target, (kind, sites) in EXPECTED_REFS.items():
        actual = {(ref_kind, site) for ref_kind, site, _ in hits[target]}
        if actual != {(kind, site) for site in sites}:
            raise ValueError(f"unexpected references to {target:#x}: {actual}")
    for slot in singleton_slots:
        if any(mnemonic == "lea" for _, _, mnemonic in hits[slot]):
            raise ValueError(f"address taken for a module singleton slot {slot:#x}")

    base = load_base(image)
    for rva in (SINGLETON, 0x49EC98, 0x49EA48):
        (pointer,) = image.unpack("Q", rva)
        data = struct.pack("<Q", pointer)
        if (pointer == 0 or base <= pointer < base + len(image.data) or
                image.data.find(data) != rva or image.data.find(data, rva + 1) != -1):
            raise ValueError(f"unexpected captured aliases for pointer at {rva:#x}")
    if image.unpack("Q", 0x49ECA0)[0] - image.unpack("Q", 0x49EC98)[0] != 44 * 8:
        raise ValueError("unexpected module vector size")
    if image.unpack("Q", 0x467918) != (base + 0x46DCF0,):
        raise ValueError("unexpected association vtable pointer")

    decoder = make_decoder()
    verify_operand(image, decoder, 0x48D7F, 0, "rsi", 0x94, 16)
    verify_operand(image, decoder, 0x48D87, 0, "rsi", 0xA4, 8)
    for register, offsets, addresses in READS:
        for offset, address in zip(offsets, addresses, strict=True):
            verify_operand(image, decoder, address, 1, register, offset, 4)
    for register, offset, addresses in WRITES:
        for address in addresses:
            verify_operand(image, decoder, address, 0, register, offset, 4)
    verify_operand(image, decoder, 0xCD733, 0, "rax", 0x94, 4)
    return tuple(value - base for value in image.unpack("29Q", 0x46DD00))


def compare_code(first, second, virtuals):
    # Keep the manually reviewed pointer flows reproducible across versions.
    starts = (
        0x3DA90, 0x3DB00, 0x3E140, 0x3E380, 0x4F850, 0x48C30, 0x49210,
        0x523E0, 0x52570, 0x5230, 0x6250, 0x2E410, 0x30C20, 0x30CC0, 0x8A590,
        0xA77D0, 0xE82C0,
    ) + tuple(virtuals) + tuple(EXPECTED_REFS[ACCESSOR][1])
    spans = {
        (function.start, function.end)
        for address in starts
        if (function := first.function_at(address)) is not None
    }
    spans.update({(0x49070, 0x49203), (0x3DA70, 0x3DA89), (0x3E6D0, 0x3E6D8),
                  (0x3E750, 0x3E758), (0x9970, 0x999B)})
    for begin, end in sorted(spans):
        if first.read(begin, end - begin) != second.read(begin, end - begin):
            raise ValueError(f"different audited instructions at {begin:#x}..{end:#x}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2)
    args = parser.parse_args()
    try:
        first, second = [Image(path) for path in args.images]
        virtuals = verify(first)
        if virtuals != verify(second):
            raise ValueError("association virtual tables differ")
        compare_code(first, second, virtuals)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print("Both captures match the audited #43 references, slot operands and lifecycle code.")


if __name__ == "__main__":
    main()
