"""Validate engine archetype coverage against the identity registry.

Run:
    python Tools/PartSystem/validate_engine_archetypes.py
"""
from __future__ import annotations

import json
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IDENTITY_PATH = ROOT / "Data" / "PartSystem" / "part_identity_registry.json"
ARCHETYPES_PATH = ROOT / "Data" / "PartSystem" / "engine_archetypes.json"
CLASS_KEYS = ("C1", "C2", "C3", "C4", "C5", "C6")
LOCALES = ("en", "zh-Hans")
MOTIVE_TYPES = {"ENG", "SRB"}


def nonempty_text(value: object) -> bool:
    return isinstance(value, str) and bool(value.strip())


def localized(value: object) -> bool:
    return isinstance(value, dict) and all(nonempty_text(value.get(loc)) for loc in LOCALES)


def main() -> int:
    errors: list[str] = []
    identity = json.loads(IDENTITY_PATH.read_text(encoding="utf-8"))
    doc = json.loads(ARCHETYPES_PATH.read_text(encoding="utf-8"))
    if doc.get("schema") != "cosmfoundry.engine_archetypes" or doc.get("schema_version") != 1:
        errors.append("unexpected engine_archetypes schema/header")

    classes = doc.get("classes")
    mappings = doc.get("parts")
    if not isinstance(classes, dict):
        errors.append("classes must be an object")
        classes = {}
    if not isinstance(mappings, list):
        errors.append("parts must be an array")
        mappings = []
    if tuple(classes) != CLASS_KEYS:
        errors.append(f"classes must be exactly {CLASS_KEYS} in order")

    for key in CLASS_KEYS:
        info = classes.get(key)
        if not isinstance(info, dict):
            errors.append(f"missing class {key}")
            continue
        if not nonempty_text(info.get("name")):
            errors.append(f"{key}: missing name")
        if not localized(info.get("display_name")):
            errors.append(f"{key}: display_name needs en and zh-Hans")
        if not localized(info.get("role")) or not localized(info.get("design_focus")):
            errors.append(f"{key}: role/design_focus need en and zh-Hans")
        if not isinstance(info.get("reference_engines"), list) or not info["reference_engines"]:
            errors.append(f"{key}: reference_engines must be non-empty")
        for field in ("propellant", "cycle"):
            if not nonempty_text(info.get(field)):
                errors.append(f"{key}: missing {field}")
        for field in ("must_have", "avoid"):
            if not isinstance(info.get(field), list) or not info[field] or not all(nonempty_text(v) for v in info[field]):
                errors.append(f"{key}: {field} must be a non-empty list of strings")

    identities = {p["part_id"]: p for p in identity.get("parts", [])}
    motive = {pid for pid, p in identities.items() if p.get("part_type") in MOTIVE_TYPES}
    mapped: dict[str, str] = {}
    active_count: Counter[str] = Counter()
    reserved_count: Counter[str] = Counter()

    for index, row in enumerate(mappings):
        if not isinstance(row, dict):
            errors.append(f"parts[{index}] must be an object")
            continue
        pid = row.get("part_id")
        cls = row.get("engine_class")
        if pid not in identities:
            errors.append(f"parts[{index}]: unknown part_id {pid!r}")
            continue
        if pid in mapped:
            errors.append(f"duplicate mapping for {pid}")
        if identities[pid].get("part_type") not in MOTIVE_TYPES:
            errors.append(f"{pid}: only ENG/SRB parts belong in engine archetypes")
        if cls not in classes:
            errors.append(f"{pid}: unknown engine_class {cls!r}")
            continue
        mapped[pid] = cls
        if not nonempty_text(row.get("model_brief")):
            errors.append(f"{pid}: missing model_brief")
        if identities[pid].get("status") == "active":
            active_count[cls] += 1
        elif identities[pid].get("status") == "reserved":
            reserved_count[cls] += 1

    missing = sorted(motive - set(mapped))
    extra = sorted(set(mapped) - motive)
    if missing:
        errors.append(f"unmapped ENG/SRB part IDs: {missing}")
    if extra:
        errors.append(f"mapped non-engine part IDs: {extra}")
    for key in CLASS_KEYS:
        total = active_count[key] + reserved_count[key]
        if total == 0:
            errors.append(f"{key}: no parts assigned")
        if active_count[key] == 0 and reserved_count[key] == 0:
            errors.append(f"{key}: uncovered class")

    if errors:
        print(f"FAIL ({len(errors)} errors)", file=sys.stderr)
        for message in errors:
            print(" -", message, file=sys.stderr)
        return 1

    print(f"PASS: {len(mappings)} engine/SRB parts across six archetypes")
    for key in CLASS_KEYS:
        print(f"  {key} {classes[key]['name']}: active={active_count[key]} reserved={reserved_count[key]}")
    print("reserved class completions:", sorted(pid for pid, cls in mapped.items()
          if identities[pid].get("status") == "reserved"
          and active_count[cls] == 0))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
