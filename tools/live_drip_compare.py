"""Read an existing Lunar/Drip process and compare it with the two approved images.

Uses PROCESS_QUERY_INFORMATION | PROCESS_VM_READ only, GETs the two loopback
state APIs, and writes a JSON observation. It does not attach an agent, execute
target code, change configuration, or save a new memory image. Runtime values
are observations of this session, not original defaults or restoration inputs.
Requires the same capstone/unicorn packages as the existing image audit tools.
"""

import argparse
from collections import Counter
import ctypes
from ctypes import wintypes as w
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import struct
import urllib.request

from image_index import Image, make_decoder
from module_index import collect, load_base
from module_settings_index import refresh_index


ROOT = Path(__file__).resolve().parents[1]
PROBES = (0x3E780, 0x55C20, 0xB5BF0, 0x83B30)
FORMATS = {"bool": "B", "u32": "I", "i32": "i", "f32": "f"}


class MemoryRegion(ctypes.Structure):
    _fields_ = [("base", ctypes.c_void_p), ("allocation", ctypes.c_void_p),
                ("allocation_protect", w.DWORD), ("partition", w.WORD),
                ("size", ctypes.c_size_t), ("state", w.DWORD),
                ("protect", w.DWORD), ("kind", w.DWORD)]


class ProcessReader:
    def __init__(self, pid):
        if ctypes.sizeof(ctypes.c_void_p) != 8:
            raise RuntimeError("Use 64-bit Python")
        self.k = ctypes.WinDLL("kernel32", use_last_error=True)
        self.p = ctypes.WinDLL("psapi", use_last_error=True)
        self.k.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
        self.k.OpenProcess.restype = w.HANDLE
        self.k.CloseHandle.argtypes = [w.HANDLE]
        self.k.ReadProcessMemory.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                             ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
        self.k.ReadProcessMemory.restype = w.BOOL
        self.k.VirtualQueryEx.argtypes = [w.HANDLE, ctypes.c_void_p,
                                         ctypes.POINTER(MemoryRegion), ctypes.c_size_t]
        self.k.VirtualQueryEx.restype = ctypes.c_size_t
        self.p.EnumProcessModulesEx.argtypes = [w.HANDLE, ctypes.POINTER(w.HMODULE),
                                               w.DWORD, ctypes.POINTER(w.DWORD), w.DWORD]
        self.p.EnumProcessModulesEx.restype = w.BOOL
        self.p.GetModuleFileNameExW.argtypes = [w.HANDLE, w.HMODULE, w.LPWSTR, w.DWORD]
        self.p.GetModuleFileNameExW.restype = w.DWORD
        self.handle = self.k.OpenProcess(0x410, False, pid)
        if not self.handle:
            raise ctypes.WinError(ctypes.get_last_error())

    def close(self):
        self.k.CloseHandle(self.handle)

    def read(self, address, count):
        buffer = ctypes.create_string_buffer(count)
        got = ctypes.c_size_t()
        if not self.k.ReadProcessMemory(self.handle, address, buffer, count, ctypes.byref(got)):
            raise ctypes.WinError(ctypes.get_last_error())
        if got.value != count:
            raise RuntimeError(f"Short read at {address:#x}: {got.value}/{count}")
        return buffer.raw

    def pointer(self, address):
        return struct.unpack("<Q", self.read(address, 8))[0]

    def modules(self):
        modules = (w.HMODULE * 2048)()
        needed = w.DWORD()
        if not self.p.EnumProcessModulesEx(self.handle, modules, ctypes.sizeof(modules),
                                          ctypes.byref(needed), 3):
            raise ctypes.WinError(ctypes.get_last_error())
        if needed.value > ctypes.sizeof(modules):
            raise RuntimeError("Module buffer too small")
        result = []
        for module in modules[:needed.value // ctypes.sizeof(w.HMODULE)]:
            name = ctypes.create_unicode_buffer(32768)
            if not self.p.GetModuleFileNameExW(self.handle, module, name, len(name)):
                raise ctypes.WinError(ctypes.get_last_error())
            result.append({"base": hex(module), "path": name.value})
        return result

    def allocations(self):
        address = 0
        allocations = {}
        while address < 0x7FFFFFFEFFFF:
            region = MemoryRegion()
            if not self.k.VirtualQueryEx(self.handle, address, ctypes.byref(region),
                                         ctypes.sizeof(region)):
                raise ctypes.WinError(ctypes.get_last_error())
            end = (region.base or 0) + region.size
            if end <= address:
                raise RuntimeError("Non-progressing memory query")
            if region.state == 0x1000:
                entry = allocations.setdefault(region.allocation, {"end": end, "size": 0,
                                                    "executable": False, "kind": region.kind})
                entry["end"] = max(entry["end"], end)
                entry["size"] += region.size
                entry["executable"] |= bool(region.protect & 0xF0)
            address = end
        return allocations


def api_state(port):
    try:
        request = urllib.request.Request(f"http://127.0.0.1:{port}/api/state", method="GET")
        with urllib.request.urlopen(request, timeout=8) as response:
            return json.load(response)
    except Exception as error:
        return {"error": str(error)}


def compare_text(reader, base, image):
    section = next(s for s in image.sections if s.name == ".text")
    actual = reader.read(base + section.start, section.size)
    expected = bytearray(image.read(section.start, section.size))
    rva, size = image.directory(5)
    position, relocated = rva, 0
    while position < rva + size:
        page, block_size = image.unpack("II", position)
        if block_size < 8 or position + block_size > rva + size:
            raise ValueError("Invalid relocation block")
        for entry, in struct.iter_unpack("<H", image.read(position + 8, block_size - 8)):
            kind, target = entry >> 12, page + (entry & 0xFFF)
            if section.start <= target < section.start + section.size and kind:
                if kind != 10 or target + 8 > section.start + section.size:
                    raise ValueError("Unexpected .text relocation")
                value, = image.unpack("Q", target)
                value = (value + base - load_base(image)) & 0xFFFFFFFFFFFFFFFF
                struct.pack_into("<Q", expected, target - section.start, value)
                relocated += 1
        position += block_size
    differences = [section.start + i for i, (a, b) in enumerate(zip(actual, expected)) if a != b]
    affected = sorted({f.start for rva in differences if (f := image.function_at(rva))})
    return {"rva": hex(section.start), "bytes_compared": section.size,
            "dir64_adjustments": relocated, "differing_bytes": len(differences),
            "first_differing_rvas": [hex(x) for x in differences[:32]],
            "affected_functions": [hex(x) for x in affected]}


def typed(config, offset, kind):
    value, = struct.unpack_from("<" + FORMATS[kind], config, offset)
    return value if not isinstance(value, float) or math.isfinite(value) else str(value)


def equivalent(value, expected, kind):
    if expected is None:
        return False
    if kind == "bool":
        return bool(value) == bool(expected)
    if kind == "f32" and isinstance(value, (int, float)):
        # The observed state API formats floats to four decimal places.
        return value == expected or round(value, 4) == expected
    return value == expected


def instruction_receipts(image):
    # Decode from function starts, never from an arbitrary instruction boundary.
    wanted = {0xB5C3E, 0xB5CDF, 0xB5CF9, 0xB6EEE, 0xB6F0F, 0xB6F1A, 0xB7FC7, 0xB822D, 0xB82BC,
              0xB69D6, 0xB92A5, 0xB939E, 0xB93A6,
              0xB4485, 0xB448E, 0xB4495, 0xB449D, 0x85F23, 0x83B52, 0x55E5A}
    functions = {(f.start, f.end) for address in wanted if (f := image.function_at(address))}
    functions.add((0x83B30, 0x83B82))  # Leaf callback has no unwind record.
    result = []
    for start, end in sorted(functions):
        for instruction in make_decoder().disasm(image.read(start, end - start), start):
            if instruction.address in wanted:
                result.append({"rva": hex(instruction.address),
                               "bytes": instruction.bytes.hex(),
                               "assembly": instruction.mnemonic + " " + instruction.op_str})
    if len(result) != len(wanted):
        raise RuntimeError("Missing instruction receipt")
    return result


def observe(reader, args, images):
    first = images[0]
    modules = reader.modules()
    candidates = []
    for base, allocation in reader.allocations().items():
        if not allocation["executable"] or allocation["end"] - base < len(first.data):
            continue
        try:
            if all(reader.read(base + rva, 48) == first.read(rva, 48) for rva in PROBES):
                candidates.append((base, allocation))
        except OSError:
            continue
    if len(candidates) != 1:
        raise RuntimeError(f"Expected one Drip mapping, found {len(candidates)}")
    base, allocation = candidates[0]
    catalog = json.loads(args.catalog.read_text(encoding="utf-8"))
    before = api_state(args.drip_port)
    alias = reader.pointer(base + 0x465688)
    if alias != base + 0x4A4E98:
        raise RuntimeError("Unexpected configuration alias")
    config_pointer = reader.pointer(alias)
    config = reader.read(config_pointer, catalog["size"])
    names = {int(m["object_slot_rva"], 0): m for m in catalog["modules"]}
    refresh = [refresh_index(image) for image in images]
    if refresh[0] != refresh[1]:
        raise RuntimeError("Approved images disagree on refresh metadata")
    native = []
    for module, row in zip(collect(first), refresh[0]):
        pointer = reader.pointer(base + module.slot)
        vtable = reader.pointer(pointer)
        callbacks = tuple(target - base for target in struct.unpack("<16Q", reader.read(vtable, 128)))
        data = reader.read(pointer + 0x80, 8)
        name = names[module.slot]["id"]
        native.append({"ordinal": module.ordinal, "catalog_id": name,
                       "pointer": hex(pointer), "vtable_rva": hex(vtable - base),
                       "vtable_matches": vtable == base + module.table,
                       "callback_slots_matching": sum(a == b for a, b in zip(callbacks, module.slots)),
                       "enabled_byte": data[4], "key_dword": struct.unpack_from("<I", data)[0],
                       "enable_offset": hex(row.enabled) if row.enabled is not None else None,
                       "key_offset": hex(row.key) if row.key is not None else None,
                       "config_enabled": config[row.enabled] if row.enabled is not None else None,
                       "api": before.get("objects", {}).get(name)})
    config_again = reader.read(config_pointer, catalog["size"])
    after = api_state(args.drip_port)
    reach_pointer = int(next(m["pointer"] for m in native if m["ordinal"] == 32), 0)
    freelook_pointer = int(next(m["pointer"] for m in native if m["ordinal"] == 21), 0)
    runtime_values = {
        "version_selector": struct.unpack("<i", reader.read(reader.pointer(base + 0x465210), 4))[0],
        "reach_sampled_range": struct.unpack("<f", reader.read(reach_pointer + 0xAF8, 4))[0],
        "reach_published_range": struct.unpack("<f", reader.read(reach_pointer + 0xB08, 4))[0],
        "freelook_effective_byte": reader.read(freelook_pointer + 0xCC, 1)[0],
    }
    field_reads, duplicates = [], []
    ids = Counter(f["id"] for m in catalog["modules"] for f in m["fields"])
    for module in catalog["modules"]:
        for field in module["fields"]:
            value = typed(config, field["offset"], field["type"])
            expected = before.get("values", {}).get(field["id"])
            entry = {"id": field["id"], "label": field["label"], "offset": hex(field["offset"]),
                     "type": field["type"], "memory_value": value, "api_value": expected,
                     "duplicate_id": ids[field["id"]] > 1,
                     "matches": equivalent(value, expected, field["type"])}
            field_reads.append(entry)
            if entry["duplicate_id"]:
                duplicates.append(entry)
    selected = [("reach.vertical_check", 0x2D0, "bool"), ("reach.sprint_only", 0x2D1, "bool"),
                ("reach.combo_only", 0x2D2, "bool"), ("reach.combo_limit", 0x2D4, "i32"),
                ("reach.minimum", 0x2D8, "f32"), ("reach.maximum", 0x2DC, "f32"),
                ("reach.expand_bounds", 0x2E0, "bool"), ("reach.expansion", 0x2E4, "f32"),
                ("reach.history_length", 0x2E8, "i32"), ("reach.history_adaptive", 0x2EC, "bool"),
                ("reach.history_show", 0x2ED, "bool"), ("reach.trail_red", 0x2F0, "f32"),
                ("reach.trail_green", 0x2F4, "f32"), ("reach.trail_blue", 0x2F8, "f32"),
                ("right_clicker.enabled", 0x2FC, "bool"),
                ("freelook.virtual_key", 0x21C, "u32"), ("freelook.distance", 0x220, "f32"),
                ("freelook.view_clip", 0x224, "bool"), ("freelook.clamp_pitch", 0x225, "bool"),
                ("freelook.scroll_zoom", 0x226, "bool"),
                ("friends.middle_button_enabled", 0x694, "bool"),
                ("friends.tint_members", 0x695, "bool"), ("friends.red", 0x698, "f32"),
                ("friends.green", 0x69C, "f32"), ("friends.blue", 0x6A0, "f32")]
    console = api_state(args.opendrip_port)
    counts = Counter(f["module"] for f in console.get("fields", []))
    return {"captured_utc": datetime.now(timezone.utc).isoformat(), "pid": args.pid,
            "access_mask": "0x410 (PROCESS_QUERY_INFORMATION | PROCESS_VM_READ)",
            "mapping": {"base": hex(base), "committed_bytes": allocation["size"],
                        "memory_type": hex(allocation["kind"]),
                        "in_loader_module_list": any(int(m["base"], 0) == base for m in modules),
                        "probe_rvas": [hex(x) for x in PROBES]},
            "relevant_loader_modules": [m for m in modules if any(s in m["path"].lower()
                                        for s in ("drip", "frida", "jvm.dll", "lwjgl"))],
            "text_comparisons": [dict(compare_text(reader, base, image), image=str(path))
                                 for image, path in zip(images, args.images)],
            "instruction_receipts": [dict(image=str(path), instructions=instruction_receipts(image))
                                     for image, path in zip(images, args.images)],
            "configuration": {"pointer": hex(config_pointer), "bytes_observed": len(config),
                              "unchanged_between_reads": config == config_again,
                              "api_unchanged_between_reads": before == after,
                              "api_config_unchanged_between_reads": all(before.get(key) == after.get(key)
                                  for key in ("connected", "enabled", "values", "overrides", "objects", "size")),
                              "verified_typed_fields": [{"semantic": name, "offset": hex(offset),
                                  "type": kind, "value": typed(config, offset, kind)}
                                  for name, offset, kind in selected]},
            "native_modules": native,
            "selected_runtime_values": runtime_values,
            "catalog": {"path": str(args.catalog), "modules": len(catalog["modules"]),
                        "field_entries": len(field_reads), "unique_ids": len(ids),
                        "duplicate_entries": duplicates, "typed_reads": field_reads,
                        "unambiguous_mismatches": [f for f in field_reads if not f["matches"]
                                                  and not f["duplicate_id"]]},
            "drip_api": before,
            "opendrip_api": {k: v for k, v in console.items() if k not in ("fields", "hud")},
            "opendrip_field_count": sum(counts.values()), "opendrip_fields_by_module": dict(counts),
            "opendrip_selected_fields": [f for f in console.get("fields", [])
                                         if f["id"].startswith(("reach.", "freelook.", "friends."))]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--catalog", type=Path, default=ROOT / "MockReplayNice_data/catalog_mapped.json")
    parser.add_argument("--drip-port", type=int, default=8791)
    parser.add_argument("--opendrip-port", type=int, default=8792)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.images = [ROOT / version / "driplite-candidate.memory.bin" for version in ("1.8.9", "1.21.4")]
    images = [Image(path) for path in args.images]
    reader = ProcessReader(args.pid)
    try:
        result = observe(reader, args, images)
    finally:
        reader.close()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
                           encoding="utf-8")
    print(json.dumps({"output": str(args.output), "mapping": result["mapping"],
                      "text": result["text_comparisons"],
                      "vtables_matching": sum(m["vtable_matches"] for m in result["native_modules"]),
                      "callback_slots_matching": sum(m["callback_slots_matching"] for m in result["native_modules"]),
                      "enabled_config_modules": sum(m["config_enabled"] != 0 for m in result["native_modules"]
                                                     if m["config_enabled"] is not None),
                      "catalog_mismatches": len(result["catalog"]["unambiguous_mismatches"]),
                      "opendrip_fields": result["opendrip_field_count"]}, ensure_ascii=False))


if __name__ == "__main__":
    main()
