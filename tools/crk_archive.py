"""Read the original PyInstaller delivery without running its launcher or scripts.

Extracted files stay under the caller's output directory. Python marshal/code
objects are inspected as data; none of the bundled Python or JavaScript executes.
"""

import argparse
from dataclasses import dataclass
import json
import marshal
from pathlib import Path, PurePosixPath
import struct
import zlib


MAGIC = b"MEI\x0c\x0b\x0a\x0b\x0e"
SELECTED = {
    "entry_nice", "Drip.exe", "mock_replay_nice.js", "identity.json",
    "catalog_mapped.json", "drip_lite_mapped.html", "PYZ.pyz",
    "session_nice/config_0x21.bin", "session_nice/config_0x30.bin",
    "session_nice/packed_dll.bin",
}


@dataclass
class Code:
    co_code: bytes
    co_consts: tuple
    co_names: tuple
    co_varnames: tuple
    co_filename: str
    co_name: str


class Marshal313:
    """Read Python 3.13 marshal as data, preserving the original wordcode.

    Loading a 3.13 code object with a different Python runtime can rewrite its
    opcodes. Never construct a host CodeType from the delivery's bytecode.
    """

    def __init__(self, data):
        self.data, self.offset, self.refs = data, 0, []

    def read(self, size):
        if size < 0 or self.offset + size > len(self.data):
            raise ValueError("truncated marshal value")
        value = self.data[self.offset:self.offset + size]
        self.offset += size
        return value

    def integer(self):
        return struct.unpack("<i", self.read(4))[0]

    def value(self):
        tag = self.read(1)[0]
        reference = len(self.refs) if tag & 0x80 else None
        if reference is not None:
            self.refs.append(None)
        kind = chr(tag & 0x7f)
        if kind == "r":
            result = self.refs[self.integer()]
        elif kind in ("N", "F", "T", ".", "S"):
            result = {"N": None, "F": False, "T": True, ".": Ellipsis, "S": StopIteration}[kind]
        elif kind == "i":
            result = self.integer()
        elif kind == "l":
            size = self.integer()
            result = sum(struct.unpack("<H", self.read(2))[0] << (15 * i) for i in range(abs(size)))
            if size < 0:
                result = -result
        elif kind == "g":
            result = struct.unpack("<d", self.read(8))[0]
        elif kind in ("s", "t", "u", "a", "A", "z", "Z"):
            size = self.read(1)[0] if kind in ("z", "Z") else self.integer()
            result = self.read(size)
            if kind != "s":
                result = result.decode("utf-8", "surrogatepass")
        elif kind in ("(", ")", "[", "<", ">"):
            size = self.read(1)[0] if kind == ")" else self.integer()
            values = [self.value() for _ in range(size)]
            result = values if kind == "[" else (frozenset(values) if kind == ">" else tuple(values))
        elif kind == "c":
            self.read(20)  # argcount, posonly, kwonly, stacksize, flags
            bytecode, constants, names = self.value(), self.value(), self.value()
            localsplus, _kinds = self.value(), self.value()
            filename, name, _qualname = self.value(), self.value(), self.value()
            self.read(4)  # firstlineno
            self.value()  # line table
            self.value()  # exception table
            result = Code(bytecode, constants, names, localsplus, filename, name)
        else:
            raise ValueError(f"unsupported marshal tag {kind!r} at {self.offset - 1:#x}")
        if reference is not None:
            self.refs[reference] = result
        return result


def read_archive(path):
    data = Path(path).read_bytes()
    cookie = data.rfind(MAGIC)
    if cookie < 0 or cookie + 88 > len(data):
        raise ValueError("missing PyInstaller 2.1+ cookie")
    _, size, offset, length, python, library = struct.unpack_from("!8sIIII64s", data, cookie)
    base = cookie + 88 - size
    if not 0 <= base <= base + offset <= base + offset + length <= cookie:
        raise ValueError("archive table lies outside the package")
    cursor, end = base + offset, base + offset + length
    entries = []
    while cursor < end:
        if cursor + 18 > end:
            raise ValueError("truncated archive record")
        n, position, packed, unpacked, compressed, kind = struct.unpack_from("!iIIIBc", data, cursor)
        if n < 19 or cursor + n > end or position + packed > offset:
            raise ValueError("invalid archive record")
        name = data[cursor + 18:cursor + n].rstrip(b"\0").decode("utf-8").replace("\\", "/")
        entries.append(dict(name=name, kind=kind.decode("ascii"), offset=position,
                            packed=packed, unpacked=unpacked, compressed=compressed))
        cursor += n
    metadata = dict(cookie=cookie, package_base=base, toc_offset=offset, toc_size=length,
                    python=python, library=library.rstrip(b"\0").decode("ascii"))
    return data, metadata, entries


def payload(data, metadata, entry):
    start = metadata["package_base"] + entry["offset"]
    value = data[start:start + entry["packed"]]
    if entry["compressed"]:
        value = zlib.decompress(value)
    if len(value) != entry["unpacked"]:
        raise ValueError(f"size mismatch: {entry['name']}")
    return value


def safe_destination(root, name):
    relative = PurePosixPath(name)
    if relative.is_absolute() or any(part in ("..", ".") or ":" in part for part in relative.parts):
        raise ValueError(f"unsafe archive path: {name}")
    destination = root.joinpath(*relative.parts).resolve()
    if not destination.is_relative_to(root.resolve()):
        raise ValueError(f"path escaped output directory: {name}")
    return destination


def pyz_members(data):
    if data[:4] != b"PYZ\0":
        raise ValueError("missing PYZ header")
    offset, = struct.unpack_from("!I", data, 8)
    table = dict(marshal.loads(data[offset:]))
    return {name: zlib.decompress(data[start:start + length])
            for name, (_kind, start, length) in table.items()
            if name in ("mock_bootstrap", "panel_live", "_opcode_metadata")}


def inspect_code(data, output):
    reader = Marshal313(data)
    code = reader.value()
    if not isinstance(code, Code) or reader.offset != len(data):
        raise ValueError("expected a marshalled code object")
    with output.open("w", encoding="utf-8") as stream:
        def walk(current, name):
            stream.write(f"CODE {name} file={current.co_filename!r} names={current.co_names!r}\n")
            for index, value in enumerate(current.co_consts):
                if isinstance(value, Code):
                    walk(value, name + "." + value.co_name)
                else:
                    stream.write(f"\nCONST {name}[{index}]\n{value!s}\n")
        walk(code, code.co_name)
    return code


def literal_opcode_names(metadata):
    # The bundled CPython metadata supplies numeric opcode assignments. Only
    # adjacent literal name/value pairs are needed for this delivery's bytecode.
    # This is an annotated wordcode listing, not a cross-version decompiler.
    constants = metadata.co_consts
    return {value: name for name, value in zip(constants, constants[1:])
            if isinstance(name, str) and name.isupper() and type(value) is int
            and 0 <= value < 256}


def wordcode_listing(code, names, destination):
    with destination.open("w", encoding="utf-8") as stream:
        def walk(current, path):
            stream.write(f"\nCODE {path} locals={current.co_varnames!r}\n")
            extended = 0
            for offset in range(0, len(current.co_code), 2):
                opcode, low = current.co_code[offset:offset + 2]
                name = names.get(opcode, f"UNKNOWN_{opcode}")
                arg = extended | low
                if name == "EXTENDED_ARG":
                    extended = arg << 8
                    continue
                extended = 0
                if name == "CACHE":
                    continue
                annotation = ""
                if name in ("LOAD_CONST", "RETURN_CONST"):
                    constant = current.co_consts[arg]
                    annotation = ("code " + constant.co_name) if isinstance(constant, Code) else repr(constant)[:220]
                elif name in ("LOAD_GLOBAL", "LOAD_ATTR", "LOAD_SUPER_ATTR"):
                    index = arg >> (2 if name == "LOAD_SUPER_ATTR" else 1)
                    annotation = current.co_names[index]
                elif name in ("LOAD_NAME", "STORE_NAME", "STORE_GLOBAL", "IMPORT_NAME",
                              "IMPORT_FROM", "DELETE_NAME", "DELETE_GLOBAL", "STORE_ATTR"):
                    annotation = current.co_names[arg]
                elif name in ("LOAD_FAST", "LOAD_FAST_CHECK", "STORE_FAST", "DELETE_FAST"):
                    annotation = current.co_varnames[arg]
                elif name in ("LOAD_FAST_LOAD_FAST", "STORE_FAST_LOAD_FAST", "STORE_FAST_STORE_FAST"):
                    annotation = repr((current.co_varnames[arg >> 4], current.co_varnames[arg & 15]))
                stream.write(f"{offset:5} {name:30} {arg:5} {annotation}\n")
            for child in current.co_consts:
                if isinstance(child, Code):
                    walk(child, path + "." + child.co_name)
        walk(code, code.co_name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--output", type=Path, default=Path("out/crk-analysis"))
    args = parser.parse_args()
    data, metadata, entries = read_archive(args.archive)
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "archive.json").write_text(
        json.dumps(dict(metadata=metadata, entries=entries), ensure_ascii=False, indent=2), encoding="utf-8")
    codes = {}
    for entry in entries:
        name = entry["name"]
        if name not in SELECTED:
            continue
        value = payload(data, metadata, entry)
        target = safe_destination(args.output, name)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(value)
        print(f"{name}: {len(value)} bytes")
        if name == "entry_nice":
            codes[name] = inspect_code(value, args.output / (name + "-constants.txt"))
        if name == "PYZ.pyz":
            for module, body in pyz_members(value).items():
                (args.output / (module + ".marshal")).write_bytes(body)
                codes[module] = inspect_code(body, args.output / (module + "-constants.txt"))
    if metadata["python"] == 313 and "_opcode_metadata" in codes:
        names = literal_opcode_names(codes["_opcode_metadata"])
        for name, code in codes.items():
            if name != "_opcode_metadata":
                wordcode_listing(code, names, args.output / (name + "-wordcode.txt"))
    print(json.dumps(metadata, ensure_ascii=False))


if __name__ == "__main__":
    main()
