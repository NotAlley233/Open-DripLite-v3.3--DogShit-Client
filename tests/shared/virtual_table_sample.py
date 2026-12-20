"""Check documented virtual dispatches against table stores in both approved images."""

import argparse
from pathlib import Path
import re
import sys

from capstone.x86_const import X86_OP_MEM, X86_OP_REG

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from module_index import Image, collect, load_base, make_decoder, rip_target


# Addresses of LEA followed by a store into the object, never a guessed
# table base obtained by subtracting a slot from a known function pointer.
TABLE_LOADS = (
    0x7a4f, 0x83a4, 0x1daaa, 0x3e3dc, 0x3e97f, 0x3e8ad, 0x9964a, 0x961a0,
    0xbef09, 0xd08f9, 0x282e09, 0xfd8c1, 0xf7191, 0xf8aaf, 0x158d61,
    0x1c99cb, 0x1d7233, 0x1e7a79, 0x1f3ccb, 0x1f8c8f, 0x210ae5, 0x2147f9,
    0x21820f, 0x21b289, 0x266c6f, 0x2a42f3,
)
# Restrict the review to explicit slot -> RVA notations, including parallel lists.
PAIR = re.compile(
    r"(?P<slots>\+0x[\da-f]{1,3}(?:\s*/\s*\+?0x[\da-f]{1,3})*)"
    r"(?:。(?:虚表|表)\s*(?P<table>0x[\da-f]+)\s*中(?:两|各)?槽)?"
    r"\s*(?:→|对应|指向|调用|->)\s*"
    r"(?P<targets>0x[\da-f]{4,6}(?:\s*/\s*0x[\da-f]{4,6})*)", re.I)
OWNER = re.compile(r"(0x4[67][\da-f]{4})\s*(?:的|通过|均由|虚槽|的虚槽)?\s*$", re.I)


def table_index(image):
    base = load_base(image)
    modules = collect(image)
    assert len(modules) == 44
    tables = {m.table for m in modules}
    decoder = make_decoder()
    for site in TABLE_LOADS:
        load, store = decoder.disasm(image.read(site, 20), site, count=2)
        table = rip_target(load)
        assert load.mnemonic == "lea" and table and load.operands[0].type == X86_OP_REG, hex(site)
        dst, src = store.operands
        assert (store.mnemonic == "mov" and dst.type == X86_OP_MEM and dst.mem.base and
                src.type == X86_OP_REG and src.reg == load.operands[0].reg and dst.size == 8), hex(site)
        tables.add(table)

    text = next(s for s in image.sections if s.name == ".text")
    result = {}
    for table in tables:
        entries = {}
        for offset in range(0, 0x1000, 8):
            if offset and table + offset in tables:
                break
            target = image.unpack("Q", table + offset)[0] - base
            if target not in text:
                break
            entries[offset] = target
        assert entries, hex(table)
        result[table] = entries
    return result


def addresses(group):
    return [int(value, 16) for value in re.findall(r"0x[\da-f]+", group, re.I)]


def check_claims(index):
    errors = []
    checked = owned = 0
    files = set()
    for path in sorted((ROOT / "evidence").rglob("*.md")):
        for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            line = line.replace("`", "")
            for match in PAIR.finditer(line):
                prefix = line[:match.start()].rstrip()
                if prefix.endswith("句柄"):
                    continue  # JNI member handle followed by a direct helper call.
                before = OWNER.search(prefix)
                owner = match["table"] or (before[1] if before else None)
                slots = addresses(match["slots"])
                targets = addresses(match["targets"])
                where = f"{path.relative_to(ROOT)}:{lineno}"
                if len(slots) != len(targets):
                    errors.append(f"{where}: unequal list lengths in {match[0]}")
                    continue
                candidates = {int(owner, 16)} if owner else set(index)
                for slot, target in zip(slots, targets):
                    candidates = {t for t in candidates if index.get(t, {}).get(slot) == target}
                if not candidates:
                    scope = owner or "any single recovered table"
                    errors.append(f"{where}: {match[0]} does not match {scope}")
                checked += len(slots)
                if owner:
                    owned += len(slots)
                files.add(path)
    if errors:
        raise AssertionError("\n".join(errors))
    assert checked and owned
    print(f"{len(index)} tables, {checked} slot references ({owned} with explicit owner) in {len(files)} files")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    first, second = (table_index(Image(path)) for path in parser.parse_args().images)
    assert first == second, "recovered slot targets differ between versions"
    check_claims(first)


if __name__ == "__main__":
    main()
