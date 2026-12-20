#!/usr/bin/env python3
"""Build and verify remapped JVM fixtures for the alternate host-naming profiles.

The game fixtures in tests/jvm use the legacy Notch and modern obfuscated host
names. This tool rewrites their class files to legacy MCP/SRG and modern
official/SRG names using the generated tables in src/jvm/host_mapping_data.cpp,
then runs tests/jvm/native_load.py against each profile. It is self-contained:
the class-file rewriter only needs Python and the JDK's javac/java.
Additional profiles use host_revision_data.inc to stress the revised JNI
lookups with the full fixture. See tests/compat for independent ABI checks.

Usage:
  python -B tools/host_profile_fixtures.py --build build/review-player-controls \
      --output out/mapping/profile-fixtures --modes default,trajectory,beds
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "src" / "jvm" / "host_mapping_data.cpp"
SOURCE = ROOT / "tests" / "jvm"
REVISIONS = {
    "modern_intermediary": ("modern_intermediary", 54),
    **{f"legacy_notch_{s}": ("legacy_notch", s) for s in (13, 23)},
    **{f"modern_notch_{s}": ("modern_notch", s) for s in (47, 49, 50, 51, 53)},
}


def _cstr(text: str) -> str:
    return json.loads('"' + text + '"')


class MappingData:
    """The generated host mapping tables, loaded without external mappings."""

    def __init__(self, path: Path = DATA):
        text = path.read_text(encoding="utf-8")

        def block(decl: str) -> str:
            start = text.index(decl)
            start = text.index("{", start) + 1
            end = text.index("\n};", start)
            return text[start:end]

        legacy = block("extern const HostLegacyClass kLegacyClasses[]")
        self.legacy_classes = [(_cstr(a), _cstr(b)) for a, b in re.findall(
            r'\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\}', legacy)]
        self.legacy_alias = {}
        for cid, (notch, mcp) in enumerate(self.legacy_classes):
            self.legacy_alias[notch] = cid
            self.legacy_alias[mcp] = cid
        self.legacy_class_to_mcp = {}
        for notch, mcp in self.legacy_classes:
            self.legacy_class_to_mcp[notch] = mcp
            self.legacy_class_to_mcp[mcp] = mcp
        self.legacy_anc = self._uint_array(text, "kLegacyAncestors")
        self.legacy_anc_off = self._uint_array(text, "kLegacyAncestorOffsets")
        self.legacy_fields = self._legacy_members(text, "kLegacyFields")
        self.legacy_field_off = self._uint_array(text, "kLegacyFieldOffsets")
        self.legacy_methods = self._legacy_members(text, "kLegacyMethods")
        self.legacy_method_off = self._uint_array(text, "kLegacyMethodOffsets")

        modern = block("extern const HostModernClass kModernClasses[]")
        self.modern_classes = []
        self.modern_alias = {}
        rows = []
        for line in modern.splitlines():
            m = re.search(r'\{(?:"((?:[^"\\]|\\.)*)"|nullptr), (?:"((?:[^"\\]|\\.)*)"|nullptr), '
                          r'(?:"((?:[^"\\]|\\.)*)"|nullptr)\}', line)
            if not m:
                continue
            vals = [None if raw is None else _cstr(raw) for raw in m.groups()]
            rows.append(vals)
        # The class block spans multiple lines in the generated file; parse the
        # combined text as a fallback for nested formatting.
        if not rows:
            for m in re.finditer(r'\{(?:"((?:[^"\\]|\\.)*)"|nullptr), (?:"((?:[^"\\]|\\.)*)"|nullptr), '
                                 r'(?:"((?:[^"\\]|\\.)*)"|nullptr)\}', modern):
                rows.append([None if raw is None else _cstr(raw) for raw in m.groups()])
        self.modern_classes = rows
        for cid, (obf, official, official26) in enumerate(rows):
            for name in (obf, official, official26):
                if name is not None:
                    self.modern_alias.setdefault(name, cid)
        self.modern_obf_to_official = {}
        for obf, official, _ in rows:
            if obf is not None and official is not None:
                self.modern_obf_to_official[obf] = official
            if official is not None:
                self.modern_obf_to_official[official] = official

        self.modern_names = self._name_rows(text, "kModernNames")
        self.modern_m_anc = self._uint_array(text, "kModernMAncestors")
        self.modern_m_anc_off = self._uint_array(text, "kModernMAncestorOffsets")
        self.modern_fields = self._modern_members(text, "kModernFields")
        self.modern_field_off = self._uint_array(text, "kModernFieldOffsets")
        self.modern_methods = self._modern_members(text, "kModernMethods")
        self.modern_method_off = self._uint_array(text, "kModernMethodOffsets")
        # Fixture-only base classes (such as FixtureBounds) hold fields that a
        # mapped host class inherits in the fixture hierarchy. Map those fields
        # through a mapped subclass when the base itself is not in the tables.
        self.fallback_owners = {}
        # Anonymous fixture subclasses can override mapped host methods; their
        # own class name is not in the tables, so resolve via fixture ancestors.
        self.fixture_ancestors = {}
        self.declared_fields = {}
        self.declared_methods = {}

    @staticmethod
    def _uint_array(text: str, name: str):
        start = text.index(f"extern const uint32_t {name}[]")
        start = text.index("{", start) + 1
        end = text.index("};", start)
        return [int(v) for v in re.findall(r"\d+", text[start:end])]

    @staticmethod
    def _name_rows(text: str, name: str):
        start = text.index(f"extern const HostNameRow {name}[]")
        start = text.index("{", start) + 1
        end = text.index("\n};", start)
        return [(_cstr(a), int(b)) for a, b in re.findall(
            r'\{"((?:[^"\\]|\\.)*)", (\d+)\}', text[start:end])]

    @staticmethod
    def _legacy_members(text: str, name: str):
        start = text.index(f"extern const HostLegacyMember {name}[]")
        start = text.index("{", start) + 1
        end = text.index("\n};", start)
        return [(int(cid), _cstr(a), _cstr(b), _cstr(c), _cstr(d)) for cid, a, b, c, d in re.findall(
            r'\{(\d+), "((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\}',
            text[start:end])]

    @staticmethod
    def _modern_members(text: str, name: str):
        start = text.index(f"extern const HostModernMember {name}[]")
        start = text.index("{", start) + 1
        end = text.index("\n};", start)
        out = []
        for line in text[start:end].splitlines():
            m = re.match(r'\s*\{(\d+), "((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)", '
                         r'"((?:[^"\\]|\\.)*)", (nullptr|"(?:[^"\\]|\\.)*"), '
                         r'"((?:[^"\\]|\\.)*)", (nullptr|"(?:[^"\\]|\\.)*")\},', line)
            if not m:
                continue
            cid, obf, official, srg, official26, desc_m, desc_n = m.groups()
            opt = lambda raw: None if raw == "nullptr" else _cstr(raw[1:-1])
            out.append((int(cid), _cstr(obf), _cstr(official), _cstr(srg),
                        opt(official26), _cstr(desc_m), opt(desc_n)))
        return out

    def class_target(self, profile: str, name: str) -> str:
        legacy = profile.startswith("legacy")
        source_map = self.legacy_class_to_mcp if legacy else self.modern_obf_to_official
        if name in source_map:
            return source_map[name]
        dollar = name.rfind("$")
        if dollar > 0:
            outer = name[:dollar]
            mapped = source_map.get(outer)
            if mapped is not None:
                return mapped + name[dollar:]
        return name

    def descriptor_target(self, profile: str, desc: str) -> str:
        if not desc:
            return desc
        out = []
        i = 0
        while i < len(desc):
            if desc[i] == "L":
                end = desc.find(";", i + 1)
                if end < 0:
                    out.append(desc[i:])
                    break
                out.append("L" + self.class_target(profile, desc[i + 1:end]) + ";")
                i = end + 1
            else:
                out.append(desc[i])
                i += 1
        return "".join(out)

    def _ancestors(self, ancestors, offsets, cid):
        return ancestors[offsets[cid]:offsets[cid + 1]]

    def map_member(self, profile: str, owner: str, name: str, desc: str, is_method: bool):
        if name.startswith("<"):
            return name, self.descriptor_target(profile, desc)
        legacy = profile.startswith("legacy")
        target_desc = self.descriptor_target(profile, desc)
        if owner in self.fixture_ancestors:
            chain = [owner, *self.fixture_ancestors[owner]]
            declarations = self.declared_methods if is_method else self.declared_fields
            declaring = [candidate for candidate in chain
                         if (name, desc) in declarations.get(candidate, ())]
            lookup_chain = declaring or chain
        else:
            lookup_chain = [owner]
        owners = []
        for candidate in lookup_chain:
            for resolved in (candidate, *self.fallback_owners.get(candidate, ())):
                if resolved not in owners:
                    owners.append(resolved)
        if legacy:
            rows = self.legacy_methods if is_method else self.legacy_fields
            row_off = self.legacy_method_off if is_method else self.legacy_field_off
            for candidate in owners:
                cid = self.legacy_alias.get(candidate)
                if cid is None:
                    continue
                for ancestor in self._ancestors(self.legacy_anc, self.legacy_anc_off, cid):
                    begin, end = row_off[ancestor], row_off[ancestor + 1]
                    for row in rows[begin:end]:
                        _, notch, mcp, srg, row_desc = row
                        if name not in (notch, mcp, srg) or row_desc != target_desc:
                            continue
                        if profile.endswith("srg"):
                            target = srg or mcp or notch
                        else:
                            target = mcp or notch
                        return target or name, target_desc
            return name, target_desc
        rows = self.modern_methods if is_method else self.modern_fields
        row_off = self.modern_method_off if is_method else self.modern_field_off
        for candidate in owners:
            cid = self.modern_alias.get(candidate)
            if cid is None:
                continue
            for ancestor in self._ancestors(self.modern_m_anc, self.modern_m_anc_off, cid):
                begin, end = row_off[ancestor], row_off[ancestor + 1]
                for row in rows[begin:end]:
                    _, obf, official, srg, _official26, desc_m, _desc_n = row
                    if name not in (obf, official, srg) or desc_m != target_desc:
                        continue
                    if profile.endswith("srg"):
                        target = srg or official or obf
                    else:
                        target = official or obf
                    return target or name, target_desc
        return name, target_desc


class RevisionMapping(MappingData):
    def __init__(self):
        super().__init__()
        text = DATA.with_name("host_revision_data.inc").read_text(encoding="utf-8")
        self.targets = {}
        for label in ("classes", "members"):
            body = text.split(f"RevisionAlias revision_{label}[] = {{", 1)[1].split("};", 1)[0]
            rows = re.findall(r'\{HostMapping::(\w+), (\d+), (\d+), "([^"]+)", "([^"]+)"\}', body)
            for profile, (family, selector) in REVISIONS.items():
                self.targets[profile, label] = {key: target for mapping, first, last, key, target in rows
                                                if family == mapping and int(first) <= selector <= int(last)}

    def class_target(self, profile, name):
        if profile in REVISIONS:
            legacy = profile.startswith("legacy")
            aliases = self.legacy_alias if legacy else self.modern_alias
            if name in aliases:
                rows = self.legacy_classes if legacy else self.modern_classes
                target = self.targets[profile, "classes"].get(rows[aliases[name]][0])
                if target:
                    return target
            # Both capture families live in a single fixture. An unrelated
            # class from the other family may already own the new short name.
            if name in self.targets[profile, "classes"].values():
                return "fixture/unrelated/" + name
        return super().class_target(profile, name)

    def map_member(self, profile, owner, name, desc, is_method):
        if profile not in REVISIONS:
            return super().map_member(profile, owner, name, desc, is_method)
        # Resolve the declaring class and overload before applying the image's
        # SRG aliases. Leave unsupported fixture-only members at a distinct name.
        anchor = "legacy_srg" if profile.startswith("legacy") else "modern_srg"
        symbol, _ = super().map_member(anchor, owner, name, desc, is_method)
        # The original fixture stores the viewport in framebufferWidth/Height.
        # These image profiles publish Window.width/height instead.
        if owner == "fey" and not is_method and desc == "I" and anchor == "modern_srg":
            symbol = {"f_85361_": "f_85359_", "f_85362_": "f_85360_"}.get(symbol, symbol)
        target = self.targets[profile, "members"].get(symbol, symbol)
        return target, self.descriptor_target(profile, desc)


class ClassFile:
    """Minimal class-file parser/rewriter preserving all method bytecode."""

    def __init__(self, data: bytes):
        self.data = data
        self.pos = 0
        magic, self.minor, self.major = self._u4(), self._u2(), self._u2()
        if magic != 0xCAFEBABE:
            raise ValueError("not a class file")
        self.cp_count = self._u2()
        self.cp = [None] * self.cp_count
        i = 1
        while i < self.cp_count:
            tag = self._u1()
            entry = {"tag": tag}
            if tag == 1:
                length = self._u2()
                raw = self._bytes(length)
                entry.update(raw=raw, text=raw.decode("utf-8", "replace"))
            elif tag in (3, 4):
                entry["raw"] = self._bytes(4)
            elif tag in (5, 6):
                entry["raw"] = self._bytes(8)
                self.cp[i] = entry
                i += 2
                self.cp_count = max(self.cp_count, i)
                if i - 1 < len(self.cp):
                    self.cp[i - 1] = {"slot2": True}
                continue
            elif tag in (7, 8, 16, 19, 20):
                entry["index"] = self._u2()
            elif tag in (9, 10, 11, 12, 17, 18):
                entry["a"] = self._u2()
                entry["b"] = self._u2()
            elif tag == 15:
                entry["kind"] = self._u1()
                entry["index"] = self._u2()
            else:
                raise ValueError(f"unsupported constant pool tag {tag}")
            self.cp[i] = entry
            i += 1
        self.cp_count = len(self.cp)
        self.access = self._u2()
        self.this_class = self._u2()
        self.super_class = self._u2()
        self.interfaces = [self._u2() for _ in range(self._u2())]
        self.fields = self._members()
        self.methods = self._members()
        self.attrs = self._attrs()
        if self.pos != len(data):
            raise ValueError("trailing class bytes")

    def _u1(self):
        value = self.data[self.pos]
        self.pos += 1
        return value

    def _u2(self):
        value = struct.unpack_from(">H", self.data, self.pos)[0]
        self.pos += 2
        return value

    def _u4(self):
        value = struct.unpack_from(">I", self.data, self.pos)[0]
        self.pos += 4
        return value

    def _bytes(self, size):
        value = self.data[self.pos:self.pos + size]
        self.pos += size
        return value

    def _attrs(self):
        out = []
        for _ in range(self._u2()):
            name = self._u2()
            length = self._u4()
            out.append((name, self._bytes(length)))
        return out

    def _members(self):
        out = []
        for _ in range(self._u2()):
            access = self._u2()
            name = self._u2()
            desc = self._u2()
            attrs = self._attrs()
            out.append({"access": access, "name": name, "desc": desc, "attrs": attrs})
        return out

    def _utf8(self, index):
        return self.cp[index]["text"]

    def _add(self, entry):
        index = len(self.cp)
        self.cp.append(entry)
        return index

    def _utf8_index(self, text, cache):
        if text in cache:
            return cache[text]
        raw = text.encode("utf-8")
        index = self._add({"tag": 1, "raw": raw, "text": text})
        cache[text] = index
        return index

    def rewrite(self, mapper: MappingData, profile: str):
        new_utf8 = {}
        # Snapshot original constant-pool names before mutating entries.
        class_names = {}
        for idx in range(1, self.cp_count):
            entry = self.cp[idx]
            if entry and entry.get("tag") == 7:
                class_names[idx] = self._utf8(entry["index"])
        nat_entries = []
        refs = []
        for idx in range(1, self.cp_count):
            entry = self.cp[idx]
            if not entry:
                continue
            tag = entry.get("tag")
            if tag == 12:
                name = self._utf8(entry["a"])
                desc = self._utf8(entry["b"])
                nat_entries.append((entry, name, desc))
            elif tag in (9, 10, 11):
                owner = class_names.get(entry["a"], "")
                nat = self.cp[entry["b"]]
                name = self._utf8(nat["a"])
                desc = self._utf8(nat["b"])
                is_method = tag in (10, 11)
                target_name, target_desc = mapper.map_member(profile, owner, name, desc, is_method)
                refs.append((entry, target_name, target_desc))
            elif tag == 7:
                original = class_names[idx]
                mapped = mapper.descriptor_target(profile, original) if original.startswith("[") \
                    else mapper.class_target(profile, original)
                entry["name_idx"] = self._utf8_index(mapped, new_utf8)
                # Tag 7 uses "index" for the class name.
                entry["index"] = entry.pop("name_idx")
            elif tag == 16:
                original = self._utf8(entry["index"])
                entry["index"] = self._utf8_index(mapper.descriptor_target(profile, original), new_utf8)
        # Ref entries must be resolved before the original NameAndType entries
        # are mutated for InvokeDynamic/ConstantDynamic descriptors.
        for entry, name, desc in refs:
            name_idx = self._utf8_index(name, new_utf8)
            desc_idx = self._utf8_index(desc, new_utf8)
            entry["b"] = self._add({"tag": 12, "a": name_idx, "b": desc_idx})
        for entry, name, desc in nat_entries:
            entry["b"] = self._utf8_index(mapper.descriptor_target(profile, desc), new_utf8)
        self_name = class_names.get(self.this_class, "")
        for member in self.fields:
            owner = self_name
            name = self._utf8(member["name"])
            desc = self._utf8(member["desc"])
            target_name, target_desc = mapper.map_member(profile, owner, name, desc, False)
            member["name"] = self._utf8_index(target_name, new_utf8)
            member["desc"] = self._utf8_index(target_desc, new_utf8)
        for member in self.methods:
            owner = self_name
            name = self._utf8(member["name"])
            desc = self._utf8(member["desc"])
            target_name, target_desc = mapper.map_member(profile, owner, name, desc, True)
            member["name"] = self._utf8_index(target_name, new_utf8)
            member["desc"] = self._utf8_index(target_desc, new_utf8)
        # Remapped classes move between packages; expose the fixture's
        # package-private types and members so JNI and cross-package access
        # keep working exactly as with the original test compiler output.
        visibility = ~(0x0001 | 0x0002 | 0x0004)
        self.access = (self.access & visibility) | 0x0001
        for member in (*self.fields, *self.methods):
            member["access"] = (member["access"] & visibility) | 0x0001
        return self.name(class_names, mapper, profile)

    def name(self, class_names=None, mapper=None, profile=None):
        index = self.this_class
        if class_names is not None and index in class_names:
            original = class_names[index]
            mapped = mapper.descriptor_target(profile, original) if original.startswith("[") \
                else mapper.class_target(profile, original)
            return mapped
        return self._utf8(self.cp[index]["index"])

    def serialize(self):
        out = bytearray()
        out += struct.pack(">IHH", 0xCAFEBABE, self.minor, self.major)
        out += struct.pack(">H", len(self.cp))
        for idx in range(1, len(self.cp)):
            entry = self.cp[idx]
            if entry is None or entry.get("slot2"):
                continue
            tag = entry["tag"]
            out.append(tag)
            if tag == 1:
                raw = entry["raw"]
                out += struct.pack(">H", len(raw))
                out += raw
            elif tag in (3, 4, 5, 6):
                out += entry["raw"]
            elif tag in (7, 8, 16, 19, 20):
                out += struct.pack(">H", entry["index"])
            elif tag in (9, 10, 11, 12, 17, 18):
                out += struct.pack(">HH", entry["a"], entry["b"])
            elif tag == 15:
                out += struct.pack(">BH", entry["kind"], entry["index"])
        out += struct.pack(">HHH", self.access, self.this_class, self.super_class)
        out += struct.pack(">H", len(self.interfaces))
        for value in self.interfaces:
            out += struct.pack(">H", value)
        for members in (self.fields, self.methods):
            out += struct.pack(">H", len(members))
            for member in members:
                out += struct.pack(">HHH", member["access"], member["name"], member["desc"])
                out += struct.pack(">H", len(member["attrs"]))
                for name, raw in member["attrs"]:
                    out += struct.pack(">HI", name, len(raw))
                    out += raw
        out += struct.pack(">H", len(self.attrs))
        for name, raw in self.attrs:
            out += struct.pack(">HI", name, len(raw))
            out += raw
        return bytes(out)


def remap_directory(source: Path, target: Path, mapper: MappingData, profile: str):
    target.mkdir(parents=True, exist_ok=True)
    owners = {}
    alias = mapper.legacy_alias if profile.startswith("legacy") else mapper.modern_alias
    mapper.fallback_owners = {}
    mapper.declared_fields = {}
    mapper.declared_methods = {}
    direct_parents = {}
    for path in sorted(source.rglob("*.class")):
        cf = ClassFile(path.read_bytes())
        name = cf._utf8(cf.cp[cf.this_class]["index"])
        parents = []
        if cf.super_class:
            parents.append(cf._utf8(cf.cp[cf.super_class]["index"]))
        for interface in cf.interfaces:
            parents.append(cf._utf8(cf.cp[interface]["index"]))
        direct_parents[name] = parents
        mapper.declared_fields[name] = {
            (cf._utf8(field["name"]), cf._utf8(field["desc"])) for field in cf.fields}
        mapper.declared_methods[name] = {
            (cf._utf8(method["name"]), cf._utf8(method["desc"])) for method in cf.methods}
        super_name = parents[0] if parents else None
        if super_name and super_name not in alias and name in alias:
            mapper.fallback_owners.setdefault(super_name, []).append(name)
    mapper.fixture_ancestors = {}
    for name in direct_parents:
        order = []
        queue = list(direct_parents.get(name, ()))
        while queue:
            parent = queue.pop(0)
            if parent in order or parent == name:
                continue
            order.append(parent)
            queue.extend(direct_parents.get(parent, ()))
        mapper.fixture_ancestors[name] = order
    for path in sorted(source.rglob("*.class")):
        cf = ClassFile(path.read_bytes())
        mapped = cf.rewrite(mapper, profile)
        # Resolve the mapped name after rewrite() finished adding/mutating CP.
        out_path = target / (mapped + ".class")
        out_path.parent.mkdir(parents=True, exist_ok=True)
        if out_path in owners and owners[out_path] != path:
            raise RuntimeError(f"{profile}: both {owners[out_path]} and {path} map to {mapped}")
        owners[out_path] = path
        out_path.write_bytes(cf.serialize())
    return len(owners)


def compile_fixtures(jdk: Path, source: Path, output: Path):
    if output.exists():
        rm_tree(output)
    output.mkdir(parents=True)
    sources = sorted(str(p) for p in source.rglob("*.java"))
    subprocess.run([str(jdk / "bin" / "javac.exe"), "-d", str(output), *sources], check=True)


def rm_tree(path: Path):
    for attempt in range(5):
        try:
            shutil.rmtree(path)
            return
        except PermissionError:
            if attempt == 4:
                raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jdk", type=Path, default=Path(os.environ.get("JAVA_HOME", "")))
    parser.add_argument("--build", type=Path, required=True,
                        help="CMake build directory containing libdrip_lite.dll and jvm-fixture")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--modes", default="default,trajectory,beds,module_controls",
                        help="comma-separated native_load modes; 'default' runs mode=None")
    parser.add_argument("--profiles", default="legacy_mcp,legacy_srg,modern_mojang,modern_srg")
    parser.add_argument("--generate-only", action="store_true")
    args = parser.parse_args()

    jdk = args.jdk.resolve()
    build = args.build.resolve()
    output = args.output.resolve()
    dll = build / "libdrip_lite.dll"
    template = build / "jvm-fixture"
    if not (jdk / "bin" / "javac.exe").exists():
        raise SystemExit(f"javac not found under {jdk}")
    if not args.generate_only and not dll.exists():
        raise SystemExit(f"DLL not found: {dll}")
    if not template.is_dir():
        raise SystemExit(f"fixture build directory not found: {template}")

    mapper = RevisionMapping()
    base = output / "base" / "classes"
    print(f"compiling fixtures from {SOURCE} -> {base}", flush=True)
    compile_fixtures(jdk, SOURCE, base)
    profiles = [p for p in args.profiles.split(",") if p]
    fixtures = {}
    for profile in profiles:
        if profile not in ("legacy_mcp", "legacy_srg", "modern_mojang", "modern_srg") and profile not in REVISIONS:
            raise SystemExit(f"unknown profile: {profile}")
        target = output / profile
        if target.exists():
            rm_tree(target)
        target.mkdir(parents=True)
        count = remap_directory(base, target / "classes", mapper, profile)
        for dll_file in template.glob("*.dll"):
            shutil.copy2(dll_file, target / dll_file.name)
        fixtures[profile] = target
        print(f"remapped {count} classes -> {target} [{profile}]", flush=True)

    if args.generate_only:
        return 0

    sys.path.insert(0, str(ROOT))
    from tests.jvm import native_load  # noqa: E402

    modes = [None if m == "default" else m for m in args.modes.split(",") if m]
    failures = []
    for mode in modes:
        for profile in profiles:
            version = "1.8.9" if profile.startswith("legacy") else "1.21.4"
            fixture = fixtures[profile]
            label = mode or "default"
            print(f"RUN mode={label} profile={profile} version={version}", flush=True)
            try:
                ok = native_load.run(jdk, dll, fixture, fixture / "classes", version, mode)
            except Exception as error:  # Keep testing the remaining profiles.
                import traceback
                traceback.print_exc()
                ok = False
                print(f"FAIL mode={label} profile={profile}: {error!r}", flush=True)
            else:
                print(f"{'PASS' if ok else 'SKIP/FAIL'} mode={label} profile={profile} result={ok}",
                      flush=True)
            if not ok:
                failures.append((label, profile))
    if failures:
        print("FAILED:", failures, file=sys.stderr)
        return 1
    print(f"all profile checks passed: {len(modes) * len(profiles)} runs", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
