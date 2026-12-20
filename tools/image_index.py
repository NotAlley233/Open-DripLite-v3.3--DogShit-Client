"""Inspect an AMD64 PE captured in memory, where offsets are RVAs."""

import argparse
from bisect import bisect_right
from dataclasses import dataclass
from pathlib import Path
import struct

from capstone import CS_ARCH_X86, CS_GRP_CALL, CS_GRP_JUMP, CS_MODE_64, Cs
from capstone.x86_const import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP


@dataclass(frozen=True)
class Section:
    name: str
    start: int
    size: int
    characteristics: int

    def __contains__(self, rva):
        return self.start <= rva < self.start + self.size


@dataclass(frozen=True, order=True)
class Function:
    start: int
    end: int
    unwind: int


class Image:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        if self.data[:2] != b"MZ":
            raise ValueError("missing MZ header")
        (pe,) = self.unpack("I", 0x3C)
        if self.read(pe, 4) != b"PE\0\0":
            raise ValueError("missing PE signature")
        machine, sections = self.unpack("HH", pe + 4)
        (optional_size,) = self.unpack("H", pe + 20)
        optional = pe + 24
        if machine != 0x8664 or self.unpack("H", optional) != (0x20B,):
            raise ValueError("expected AMD64 PE32+")
        (self.entry,) = self.unpack("I", optional + 16)
        (self.preferred_base,) = self.unpack("Q", optional + 24)
        (directory_count,) = self.unpack("I", optional + 108)
        if 112 + directory_count * 8 > optional_size:
            raise ValueError("data directories extend past optional header")
        self.directories = [
            self.unpack("II", optional + 112 + index * 8)
            for index in range(directory_count)
        ]
        self.sections = []
        for index in range(sections):
            header = optional + optional_size + index * 40
            name = self.read(header, 8).rstrip(b"\0").decode("ascii")
            size, start = self.unpack("II", header + 8)
            (flags,) = self.unpack("I", header + 36)
            self.read(start, size)
            self.sections.append(Section(name, start, size, flags))

        rva, size = self.directory(3)
        if size % 12:
            raise ValueError("invalid exception directory size")
        self.functions = sorted(
            Function(*values) for values in struct.iter_unpack("<III", self.read(rva, size))
        )
        self.function_starts = [function.start for function in self.functions]

    def read(self, rva, size):
        if rva < 0 or size < 0 or rva + size > len(self.data):
            raise ValueError(f"image range {rva:#x}+{size:#x} is out of bounds")
        return self.data[rva:rva + size]

    def unpack(self, fmt, rva):
        return struct.unpack("<" + fmt, self.read(rva, struct.calcsize("<" + fmt)))

    def string(self, rva):
        end = self.data.find(b"\0", rva)
        if not 0 <= rva <= end:
            raise ValueError(f"unterminated string at {rva:#x}")
        return self.data[rva:end].decode("ascii")

    def directory(self, index):
        return self.directories[index] if index < len(self.directories) else (0, 0)

    def function_at(self, rva):
        index = bisect_right(self.function_starts, rva) - 1
        if index >= 0 and rva < self.functions[index].end:
            return self.functions[index]
        return None

    def exports(self):
        rva, size = self.directory(0)
        if not size:
            return
        ordinal_base, function_count, name_count, functions, names, ordinals = self.unpack(
            "6I", rva + 16
        )
        for index in range(name_count):
            (name,) = self.unpack("I", names + index * 4)
            (ordinal,) = self.unpack("H", ordinals + index * 2)
            if ordinal >= function_count:
                raise ValueError("export ordinal extends past address table")
            (target,) = self.unpack("I", functions + ordinal * 4)
            yield ordinal_base + ordinal, self.string(name), target


def make_decoder():
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    decoder.detail = True
    decoder.skipdata = True
    return decoder


def references(instruction):
    if not instruction.id:
        return
    branch = instruction.group(CS_GRP_CALL) or instruction.group(CS_GRP_JUMP)
    for operand in instruction.operands:
        if branch and operand.type == X86_OP_IMM:
            yield instruction.mnemonic, operand.imm
        elif operand.type == X86_OP_MEM and operand.mem.base == X86_REG_RIP:
            yield "rip", instruction.address + instruction.size + operand.mem.disp


def show_image(image, _):
    print(f"PE entry {image.entry:#x}, preferred base {image.preferred_base:#x}")
    for section in image.sections:
        print(f"{section.name:8} {section.start:#010x} +{section.size:#x}")
    print(f"{len(image.functions)} exception directory records")
    for ordinal, name, rva in image.exports():
        print(f"export {ordinal:4} {rva:#010x} {name}")


def show_functions(image, _):
    for function in image.functions:
        print(f"{function.start:#010x} {function.end:#010x} {function.unwind:#010x}")


def show_code(image, args):
    end = args.end
    if end is None:
        function = image.function_at(args.start)
        if function is None:
            raise ValueError("RVA is outside unwind ranges; give an explicit end RVA")
        end = function.end
    data = image.read(args.start, end - args.start)
    for instruction in make_decoder().disasm(data, args.start):
        refs = ", ".join(f"{kind} {target:#x}" for kind, target in references(instruction))
        assembly = f"{instruction.mnemonic:9} {instruction.op_str}"
        print(f"{instruction.address:08x}  {assembly:45} {refs}".rstrip())


def show_xrefs(image, args):
    start, end = args.start, args.end if args.end is not None else args.start + 1
    if not 0 <= start < end <= len(image.data):
        raise ValueError("invalid target RVA range")
    decoder = make_decoder()
    for function in image.functions:
        data = image.read(function.start, function.end - function.start)
        for instruction in decoder.disasm(data, function.start):
            for kind, target in references(instruction):
                if start <= target < end:
                    print(f"{instruction.address:#010x} {kind:6} {target:#010x}  "
                          f"function {function.start:#010x}")


def number(value):
    return int(value, 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    commands = parser.add_subparsers(required=True)
    for name, handler in (("info", show_image), ("functions", show_functions),
                          ("code", show_code), ("xrefs", show_xrefs)):
        command = commands.add_parser(name)
        command.set_defaults(handler=handler)
        if name in ("code", "xrefs"):
            command.add_argument("start", type=number)
            command.add_argument("end", type=number, nargs="?")
    args = parser.parse_args()
    try:
        args.handler(Image(args.image), args)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
