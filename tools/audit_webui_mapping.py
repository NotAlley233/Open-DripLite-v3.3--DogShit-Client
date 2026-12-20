#!/usr/bin/env python3
"""Report how many official Drip Web Config settings have a backend field.

The official snapshot in evidence/control/drip-official-schema.json is the
catalogue that drives web/control/index.html.  The adapter in
web/control/official-adapter.js is the single place that maps a catalogue row
(module id + visible label) to an OpenDrip control-field id, so this script
parses that table instead of duplicating it.
"""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA = ROOT / "evidence" / "control" / "drip-official-schema.json"
ADAPTER = ROOT / "web" / "control" / "official-adapter.js"

# Rows handled by dedicated adapter code rather than the alias table.
SPECIAL_HUD_ROWS = {"Hide combat", "Hide visuals", "Hide movement", "Hide utility"}


def object_body(source: str, name: str) -> str:
    start = source.index(f"const {name} = {{")
    end = source.index("};", start)
    return source[start:end]


def parse_pairs(block: str) -> dict[str, str]:
    return dict(re.findall(r"'([^']+)':'([^']+)'", block))


def parse_colors(block: str) -> dict[str, list[str]]:
    result: dict[str, list[str]] = {}
    for match in re.finditer(r"'([^']+)':\s*\[([^\]]+)\]", block):
        result[match.group(1)] = re.findall(r"'([^']+)'", match.group(2))
    return result


def parse_selects(block: str) -> dict[str, list[str]]:
    return {
        match.group(1): re.findall(r"'([^']+)'", match.group(2))
        for match in re.finditer(r"'([^']+)':\s*\{\s*ids:\s*\[([^\]]+)\]", block)
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--json", action="store_true", help="machine-readable output")
    args = parser.parse_args()

    schema = json.loads(SCHEMA.read_text(encoding="utf-8"))
    adapter = ADAPTER.read_text(encoding="utf-8")
    fields_source = (ROOT / "src" / "control" / "fields.hpp").read_text(encoding="utf-8", errors="replace")
    field_ordinals = {
        field_id: int(ordinal)
        for field_id, ordinal in re.findall(
            r'Definition\{Field::\w+,"([^"]+)","[^"]*","[^"]*","[^"]*",(\d+),', fields_source)
    }
    aliases = parse_pairs(object_body(adapter, "aliases"))
    colors = parse_colors(object_body(adapter, "colorAliases"))
    color_enables = parse_pairs(object_body(adapter, "colorEnable"))
    mappings = {key: [field] for key, field in aliases.items()}
    mappings.update({key: fields + ([color_enables[key]] if key in color_enables else [])
                     for key, fields in colors.items()})
    mappings.update(parse_selects(object_body(adapter, "multiSelect")))
    mappings.update(parse_colors(object_body(adapter, "multiToggle")))
    mappings.update({f"hud|{label}": ["hud.hidden_module_categories"] for label in SPECIAL_HUD_ROWS})
    bad_mappings = {
        key: sorted(set(fields) - field_ordinals.keys())
        for key, fields in mappings.items() if not all(field in field_ordinals for field in fields)
    }

    total = 0
    mapped = 0
    remaining: dict[str, list[str]] = {}
    for module in schema["modules"]:
        module_id = module["id"]
        missing = []
        for setting in module["settings"]:
            total += 1
            key = f"{module_id}|{setting['label']}"
            if mappings.get(key) and key not in bad_mappings:
                mapped += 1
            else:
                missing.append(setting["label"])
        if missing:
            remaining[module_id] = missing

    module_ordinals = {
        module_id: int(ordinal)
        for module_id, ordinal in re.findall(r"'([^']+)':(\d+)", object_body(adapter, "moduleOrdinal"))
    }
    key_fields = parse_pairs(object_body(adapter, "keyFields"))
    missing_key_targets = {module: field for module, field in key_fields.items() if field not in field_ordinals}
    display_key_ordinals = {ordinal for field, ordinal in field_ordinals.items() if field.endswith(".hud_key")}
    for module, ordinal in module_ordinals.items():
        if ordinal in display_key_ordinals:
            target = module.replace("-", "_") + ".hud_key"
            if field_ordinals.get(target) != ordinal:
                missing_key_targets[module] = target
            key_fields[module] = target
    keybind_count = len(key_fields) - len(missing_key_targets)
    no_enable = []
    for module in schema["modules"]:
        module_id = module["id"]
        ordinal = module_ordinals.get(module_id)
        if not any((field_id.endswith(".enabled") or field_id == "options.inputs_enabled") and field_ordinal == ordinal
                   for field_id, field_ordinal in field_ordinals.items()):
            no_enable.append(module_id)

    if args.json:
        print(json.dumps({"total": total, "mapped": mapped, "unmapped": total - mapped, "remaining": remaining,
                          "module_enables": len(schema["modules"]) - len(no_enable),
                          "modules_without_enable": no_enable,
                          "module_keybinds": keybind_count, "module_hud_keys": len(display_key_ordinals),
                          "invalid_mappings": bad_mappings,
                          "invalid_keybinds": missing_key_targets},
                         ensure_ascii=False, indent=2))
    else:
        print(f"total {total} mapped {mapped} unmapped {total - mapped}")
        for module_id, labels in remaining.items():
            print(f"{module_id}: " + "; ".join(labels))
        print(f"module enables {len(schema['modules']) - len(no_enable)}/{len(schema['modules'])}"
              + (f" (no master field: {', '.join(no_enable)})" if no_enable else ""))
        print(f"module keybinds {keybind_count}/{len(schema['modules'])}, HUD display keys {len(display_key_ordinals)}")
        for key, targets in bad_mappings.items():
            print(f"invalid mapping {key}: {', '.join(targets)}")
        for module, target in missing_key_targets.items():
            print(f"invalid keybind {module}: {target}")
    return int(bool(bad_mappings or missing_key_targets))


if __name__ == "__main__":
    raise SystemExit(main())
