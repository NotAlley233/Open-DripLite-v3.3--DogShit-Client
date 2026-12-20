"""Replay the five name tables in the two accepted images, offline.

With no arguments, verify that the checked-in C++ aliases are reproducible.
Use --write to refresh them and --report <file> for the ordered insertions.
The only inputs besides the captures are the project's existing JNI names.
"""
from __future__ import annotations

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
import struct

from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64
from unicorn.x86_const import UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RCX, UC_X86_REG_RIP, UC_X86_REG_RSP

from host_profile_fixtures import MappingData, ROOT
from image_index import Image, make_decoder, X86_OP_MEM


CAPTURES = {"1.8.9": 15, "1.21.4": 54}
LEGACY = (13, 15, 23)
MODERN = (37, 40, 43, 44, 45, 47, 49, 50, 51, 53, 54)
NAMED = 0x3B2D40
INTERMEDIARY = 0x3D47A0
OBFUSCATED = 0x3DF4D0
SRG = 0x400C50
NOTCH = 0x40F560
ENTRIES = (NAMED, INTERMEDIARY, OBFUSCATED, SRG, NOTCH)
OUTPUT = ROOT / "src/jvm/host_revision_data.inc"


def verify_gamma(image: Image):
    """Check the storage boundaries and JNI slots of both accessors."""
    decoder = make_decoder()
    for entry, direct, single, double_slot, float_slot in (
            (0x1D6690, 0x1D670A, 0x1D6734, 0x338, 0x330),
            (0x1D67E0, 0x1D685A, 0x1D687F, 0x380, 0x378)):
        function = image.function_at(entry)
        code = list(decoder.disasm(image.read(entry, function.end - entry), entry))
        branches = [(cmp.operands[-1].imm, jump.operands[0].imm)
                    for cmp, jump in zip(code, code[1:]) if cmp.mnemonic == "cmp" and jump.mnemonic == "jl"]
        slots = [(ins.address, arg.mem.disp) for ins in code for arg in ins.operands if arg.type == X86_OP_MEM]
        if (branches != [(43, direct), (25, single)] or
                not any(at < direct and slot == 0x2F8 for at, slot in slots) or
                not any(direct <= at < single and slot == double_slot for at, slot in slots) or
                not any(at >= single and slot == float_slot for at, slot in slots)):
            raise ValueError(f"unexpected gamma access at {entry:#x}")


class Replay:
    """Replace only the stack probe, key conversion and map insertion."""

    def __init__(self, version: str):
        self.image = image = Image(ROOT / version / "driplite-candidate.memory.bin")
        self.base = base = image.unpack("Q", 0x465210)[0] - 0x49E208
        if image.unpack("i", 0x49E208)[0] != CAPTURES[version]:
            raise ValueError(f"{version}: unexpected selector")
        verify_gamma(image)
        self.vm = vm = Uc(UC_ARCH_X86, UC_MODE_64)
        vm.mem_map(base, len(image.data))
        vm.mem_write(base, image.data)
        vm.mem_map(0x100000, 0x200000)
        vm.mem_write(base + 0x42C758, b"\xc3")
        vm.mem_write(base + 0x3B28F0, b"\x48\x89\xc8\xc3")  # keep the source string as the key
        vm.mem_write(base + 0x421940, b"\xc3")
        vm.hook_add(UC_HOOK_CODE, self._insert, begin=base + 0x421940, end=base + 0x421940)
        self.strings = {}
        self.writes = []

    def _pointer(self, register):
        address = self.vm.reg_read(register)
        return struct.unpack("<Q", self.vm.mem_read(address, 8))[0]

    def _string(self, register):
        rva = self._pointer(register) - self.base
        if rva not in self.strings:
            if not 0x465000 <= rva < 0x49C000:
                raise ValueError(f"unexpected string location {rva:#x}")
            self.strings[rva] = self.image.string(rva)
        return self.strings[rva]

    def _insert(self, *_):
        self.writes.append((self._string(UC_X86_REG_R8), self._string(UC_X86_REG_R9),
                            self._pointer(UC_X86_REG_RSP) - self.base))

    def run(self, entry, selector):
        vm = self.vm
        vm.mem_write(self.base + 0x49E208, struct.pack("<i", selector))
        stack, stop = 0x2FFF38, 0x101000
        vm.mem_write(stack, struct.pack("<Q", stop))
        vm.reg_write(UC_X86_REG_RSP, stack)
        vm.reg_write(UC_X86_REG_RCX, 0x110000)
        self.writes = []
        vm.emu_start(self.base + entry, stop, count=500000)
        if vm.reg_read(UC_X86_REG_RIP) != stop:
            raise RuntimeError(f"table {entry:#x}, selector {selector}: incomplete replay")
        return self.writes


def replay_tables(report=None):
    tables = {}
    images = [Replay(version) for version in CAPTURES]
    for entry in ENTRIES:
        previous = None
        for selector in range(12, 56):
            left, right = (image.run(entry, selector) for image in images)
            if left != right:
                raise ValueError(f"table {entry:#x}, selector {selector}: captures disagree")
            current = {key: value for key, value, _ in left}
            if previous != current and selector not in (*LEGACY, *MODERN, 12, 16, 24):
                raise ValueError(f"unclassified change in {entry:#x} at selector {selector}")
            if selector in (*LEGACY, *MODERN):
                tables[entry, selector] = current
                if report is not None:
                    report[f"{entry:#x}/{selector}"] = left
            previous = current
    return tables


def classes(table):
    """Include descriptor-only classes such as the local player."""
    result = {k: v.replace(".", "/") for k, v in table.items() if "." in k}
    for key, value in table.items():
        if not key.startswith(("L", "[", "(")):
            continue
        inputs, outputs = (re.findall(r"L([^;]+);", desc) for desc in (key, value))
        for source, target in zip(inputs, outputs, strict=True):
            result.setdefault(source.replace("/", "."), target)
    return result


# The legacy host changes the declared player type and moves several types
# into util.math. Use the newer keys only for the matching branch.
LEGACY_KEYS = {
    13: {"net.minecraft.client.entity.EntityPlayerSP": "net.minecraft.client.entity.EntityClientPlayerMP"},
    23: {
        "net.minecraft.util.BlockPos": "net.minecraft.util.math.BlockPos",
        "net.minecraft.util.Vec3i": "net.minecraft.util.math.Vec3i",
        "net.minecraft.util.Vec3": "net.minecraft.util.math.Vec3d",
        "net.minecraft.util.AxisAlignedBB": "net.minecraft.util.math.AxisAlignedBB",
        "net.minecraft.util.MovingObjectPosition": "net.minecraft.util.math.RayTraceResult",
        "net.minecraft.util.MovingObjectPosition$MovingObjectType": "net.minecraft.util.math.RayTraceResult$Type",
        "net.minecraft.util.IChatComponent": "net.minecraft.util.text.ITextComponent",
    },
}


def class_aliases(data, tables):
    for selector in (13, 23):
        target = classes(tables[NOTCH, selector])
        for key, anchor in classes(tables[NOTCH, 15]).items():
            cid = data.legacy_alias.get(anchor)
            if cid is None or data.legacy_classes[cid][1] != key.replace(".", "/"):
                continue
            to = LEGACY_KEYS[selector].get(key, key)
            if to in target:
                yield "legacy_notch", selector, anchor, target[to]
                if to != key:
                    for profile in ("legacy_mojang", "legacy_srg"):
                        yield profile, selector, anchor, to.replace(".", "/")

    official = classes(tables[SRG, 54])
    anchors = classes(tables[OBFUSCATED, 54])
    for selector in MODERN:
        intermediary = classes(tables[INTERMEDIARY, selector])
        obfuscated = classes(tables[OBFUSCATED, selector])
        named = classes(tables[SRG, selector])
        for key, anchor in anchors.items():
            # A method returning Team changed to PlayerTeam at 49. Its
            # descriptor is handled separately from the PlayerTeam class.
            if key == "net.minecraft.scoreboard.Team":
                continue
            cid = data.modern_alias.get(anchor)
            canonical = official.get(key, key.replace(".", "/"))
            # Some obsolete keys retain a short name that has since been
            # reassigned to an unrelated class. Never join on that name alone.
            if cid is None or data.modern_classes[cid][1] != canonical:
                continue
            if key in intermediary:
                yield "modern_intermediary", selector, anchor, intermediary[key]
            if selector < 54 and key in obfuscated:
                yield "modern_notch", selector, anchor, obfuscated[key]
            if key in named and named[key] != canonical:
                for profile in ("modern_mojang", "modern_srg"):
                    yield profile, selector, anchor, named[key]


def modern_member_keys(data, tables):
    """Join the image's logical names to the typed 54 member table.

    Prefer a matching SRG id. Only accept an id change with a verified
    declaring class. Keep overload resolution in the typed C++ lookup.
    """
    overrides = {
        "field_71428_T": "flk", "field_194147_b": "fla$b", "field_1969": "fla$b",
        "field_185305_q": "ddf", "field_180310_c": "ddf", "field_185309_u": "ddf",
        "field_185310_v": "ddf", "field_185311_w": "ddf", "m_7705_": "dwx",
    }
    index = defaultdict(list)
    for row in data.modern_fields + data.modern_methods:
        index[row[1], row[2]].append((data.modern_classes[row[0]][0], row[3]))
    named = tables[NAMED, 54]
    srg = tables[SRG, 49]
    for key, short in tables[OBFUSCATED, 54].items():
        if any(ch in key for ch in "(.;/"):
            continue
        choices = index[short, named.get(key, key)]
        expected = srg.get(key, key)
        ids = {symbol for owner, symbol in choices if symbol in (key, expected) or owner == overrides.get(key)}
        if len(ids) == 1:
            yield key, ids.pop()


def member_aliases(data, tables):
    # The camera is declared on the client as a living entity before 15.
    for profile, entry in (("legacy_notch", NOTCH), ("legacy_mojang", NAMED)):
        yield profile, 13, "field_175622_Z", tables[entry, 13]["field_71451_h"]
    yield "legacy_srg", 13, "field_175622_Z", "field_71451_h"
    # In selector 13 the client render manager field uses its older SRG id,
    # while the typed table and later captures identify the same field by
    # field_175616_W. The dump keeps the target short name `aa`.
    yield "legacy_notch", 13, "field_175616_W", "aa"
    legacy_rows = {row[3]: row for row in data.legacy_fields + data.legacy_methods}
    for key, short in tables[NOTCH, 15].items():
        row = legacy_rows.get(key)
        if not row or row[1] != short:
            continue
        for selector in (13, 23):
            target = tables[NOTCH, selector].get(key)
            if target:
                yield "legacy_notch", selector, key, target
            target = tables[NAMED, selector].get(key)
            if target and target != row[2] and target != tables[NAMED, 15].get(key):
                yield "legacy_mojang", selector, key, target
    for key, symbol in modern_member_keys(data, tables):
        for selector in MODERN:
            target = tables[INTERMEDIARY, selector].get(key)
            if target:
                yield "modern_intermediary", selector, symbol, target
            target = tables[OBFUSCATED, selector].get(key)
            if selector < 54 and target:
                yield "modern_notch", selector, symbol, target
            named = tables[NAMED, selector].get(key)
            if named and named != tables[NAMED, 54].get(key):
                yield "modern_mojang", selector, symbol, named
            srg = tables[SRG, selector].get(key)
            if selector < 50 and srg and srg != symbol:
                yield "modern_srg", selector, symbol, srg


def descriptor_aliases(tables):
    entity = "Lnet/minecraft/entity/Entity;"
    for profile in ("legacy_mojang", "legacy_srg", "legacy_notch"):
        yield profile, 13, "field_175622_Z", (
            tables[NOTCH, 13][entity] if profile == "legacy_notch" else entity)
    # 0x1d670a / 0x1d685a select direct double access up to and including 42.
    for profile in ("modern_mojang", "modern_srg", "modern_intermediary"):
        for selector in (37, 40):
            yield profile, selector, "f_92071_", "D"
    for selector in MODERN:
        if selector >= 49:
            continue
        key = "()Lnet/minecraft/scoreboard/Team;"
        for profile, entry in (("modern_intermediary", INTERMEDIARY), ("modern_notch", OBFUSCATED),
                               ("modern_mojang", NAMED), ("modern_srg", SRG)):
            if key in tables[entry, selector]:
                yield profile, selector, "m_5647_", tables[entry, selector][key]


def collect(rows):
    aliases = defaultdict(dict)
    for profile, selector, source, target in rows:
        table = aliases[profile, selector]
        if table.setdefault(source, target) != target:
            raise ValueError(f"ambiguous {profile}/{selector}: {source} -> {table[source]} or {target}")
    return aliases


def render_aliases(label, aliases):
    # Combine adjacent selectors only where the target is identical.
    intervals = []
    for profile in sorted({p for p, _ in aliases}):
        selectors = LEGACY if profile.startswith("legacy") else MODERN
        keys = sorted({k for s in selectors for k in aliases.get((profile, s), {})})
        for key in keys:
            first = last = target = None
            for selector in (*selectors, None):
                current = aliases.get((profile, selector), {}).get(key)
                if current != target:
                    if target is not None:
                        intervals.append((key, profile, first, last, target))
                    first, target = selector, current
                last = selector
    # Binary search uses the source name before the profile and interval.
    result = [f"constexpr RevisionAlias {label}[] = {{"]
    for key, profile, first, last, target in sorted(intervals):
        result.append(f'    {{HostMapping::{profile}, {first}, {last}, "{key}", "{target}"}},')
    return result + ["};", ""]


def generate(tables):
    data = MappingData()
    class_rows = collect(class_aliases(data, tables))
    member_rows = collect(member_aliases(data, tables))
    for profile, aliases in class_rows.items():
        if len(set(aliases.values())) != len(aliases):
            raise ValueError(f"reverse class name collision for {profile}")
    lines = ["// Generated by tools/image_host_mappings.py from both memory images.",
             "// Class keys use the captured short names. Member keys use typed JNI table SRG ids.", ""]
    lines += render_aliases("revision_classes", class_rows)
    lines += render_aliases("revision_members", member_rows)
    lines += render_aliases("revision_descriptors", collect(descriptor_aliases(tables)))
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    report = {} if args.report else None
    tables = replay_tables(report)
    if args.report:
        args.report.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
    source = generate(tables)
    if args.write:
        OUTPUT.write_text(source, encoding="utf-8", newline="\n")
    elif source != OUTPUT.read_text(encoding="utf-8"):
        raise SystemExit("host_revision_data.inc differs from image replay; review before using --write")
    print("Both captures agree on all ordered insertions for 5 tables, selectors 12..55.")
    for selection in LEGACY + MODERN:
        print(selection, *(f"{entry:#x}={len(tables[entry, selection])}" for entry in ENTRIES))
    print(f"{source.count('HostMapping::')} revision aliases verified")


if __name__ == "__main__":
    main()
