"""Validate the stock part identity registry against the current catalog.

Run from anywhere:
    python Tools/PartSystem/validate_part_identity_registry.py
"""
from __future__ import annotations

import json
import re
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REGISTRY_PATH = ROOT / "Data" / "PartSystem" / "part_identity_registry.json"
CATALOG_PATH = (
    ROOT
    / "Plugins"
    / "CosmVessel"
    / "Source"
    / "CosmVessel"
    / "Private"
    / "CosmVesselPartCatalog.cpp"
)

OPAQUE_ID = re.compile(r"^cfp-[0-9]{6}$")
LEGACY_ID = re.compile(r"^[a-z0-9_]+$")
MANUFACTURER = re.compile(r"^[A-Z]{2,4}$")
SERIES = re.compile(r"^X[0-9]+$")
PART_TYPE = re.compile(r"^[A-Z]{3,4}$")
PART_NAME = re.compile(r"^[A-Z0-9]{2,16}$")
VARIANT = re.compile(r"^[A-Z0-9]{1,8}$")
REVISION = re.compile(r"^[A-Z][0-9]?$")
# manufacturer-series-type-name-variant-revision
DESIGNATION = re.compile(
    r"^[A-Z]{2,4}-X[0-9]+-[A-Z]{3,4}-[A-Z0-9]{2,16}-[A-Z0-9]{1,8}-[A-Z][0-9]?$"
)
STATUSES = {"active", "reserved", "retired"}
LOCALES = ("en", "zh-Hans")
CATALOG_ROW = re.compile(
    r'\{\s*TEXT\("([^"]+)"\),\s*TEXT\("([^"]+)"\),\s*EPartCategory::(\w+),'
)
REQUIRED_FIELDS = {
    "part_id",
    "id_scheme",
    "designation",
    "display_name",
    "manufacturer",
    "series",
    "part_type",
    "part_name",
    "variant",
    "revision",
    "status",
}


def fail(errors: list[str], message: str) -> None:
    errors.append(message)


def localized(value: object, where: str, errors: list[str]) -> None:
    if not isinstance(value, dict):
        fail(errors, f"{where}: expected localized object with {LOCALES}")
        return
    for locale in LOCALES:
        text = value.get(locale)
        if not isinstance(text, str) or not text.strip():
            fail(errors, f"{where}: missing non-empty locale '{locale}'")


def main() -> int:
    errors: list[str] = []
    registry = json.loads(REGISTRY_PATH.read_text(encoding="utf-8"))
    catalog_rows = CATALOG_ROW.findall(CATALOG_PATH.read_text(encoding="utf-8-sig"))
    catalog = {pid: {"name": name, "category": category} for pid, name, category in catalog_rows}

    if len(catalog) != len(catalog_rows):
        fail(errors, "catalog contains duplicate part IDs")
    if registry.get("schema") != "cosmfoundry.part_identity_registry":
        fail(errors, "unexpected registry schema")
    if registry.get("schema_version") != 1:
        fail(errors, "schema_version must be 1")

    manufacturers = registry.get("manufacturers")
    series_rows = registry.get("series")
    part_types = registry.get("part_types")
    parts = registry.get("parts")
    if not isinstance(manufacturers, dict) or not manufacturers:
        fail(errors, "manufacturers must be a non-empty object")
        manufacturers = {}
    if not isinstance(series_rows, list) or not series_rows:
        fail(errors, "series must be a non-empty array")
        series_rows = []
    if not isinstance(part_types, dict) or not part_types:
        fail(errors, "part_types must be a non-empty object")
        part_types = {}
    if not isinstance(parts, list) or not parts:
        fail(errors, "parts must be a non-empty array")
        parts = []

    for code, info in manufacturers.items():
        if not MANUFACTURER.fullmatch(code):
            fail(errors, f"manufacturer code '{code}' must match {MANUFACTURER.pattern}")
        if not isinstance(info, dict):
            fail(errors, f"manufacturer '{code}' must be an object")
            continue
        localized(info.get("display_name"), f"manufacturer '{code}'.display_name", errors)

    for code, info in part_types.items():
        if not PART_TYPE.fullmatch(code):
            fail(errors, f"part_type '{code}' must match {PART_TYPE.pattern}")
        if not isinstance(info, dict):
            fail(errors, f"part_type '{code}' must be an object")
            continue
        localized(info.get("display_name"), f"part_type '{code}'.display_name", errors)

    series: dict[str, dict] = {}
    diameter_ladder: list[tuple[float, str]] = []
    for row in series_rows:
        if not isinstance(row, dict):
            fail(errors, "series entry must be an object")
            continue
        code = row.get("code", "")
        if not isinstance(code, str) or not SERIES.fullmatch(code):
            fail(errors, f"series code '{code}' must match {SERIES.pattern}")
            continue
        if code in series:
            fail(errors, f"duplicate series code '{code}'")
        series[code] = row
        if row.get("status") not in STATUSES:
            fail(errors, f"series '{code}' has invalid status {row.get('status')!r}")
        localized(row.get("display_name"), f"series '{code}'.display_name", errors)
        kind = row.get("kind")
        diameter = row.get("nominal_diameter_m")
        if kind == "common":
            if diameter is not None:
                fail(errors, f"common series '{code}' must not define nominal_diameter_m")
        elif kind == "diameter":
            if not isinstance(diameter, (int, float)) or isinstance(diameter, bool) or diameter <= 0:
                fail(errors, f"series '{code}' needs a positive nominal_diameter_m")
            else:
                diameter_ladder.append((float(diameter), code))
        else:
            fail(errors, f"series '{code}' has invalid kind {kind!r}")

    diameter_ladder.sort()
    for (d1, c1), (d2, c2) in zip(diameter_ladder, diameter_ladder[1:]):
        if d2 <= d1:
            fail(errors, f"diameter ladder is not strictly increasing: {c1}={d1}, {c2}={d2}")
    for code in ("X5", "X6"):
        row = series.get(code)
        if row is None:
            fail(errors, f"reserved tier '{code}' is missing")
        elif row.get("status") != "reserved":
            fail(errors, f"tier '{code}' must stay reserved until parts are authored")
    if diameter_ladder and diameter_ladder[-1][0] < 6.0 - 1e-9:
        fail(errors, "diameter ladder must reach at least 6.0 m")
    if "X0" not in series or series["X0"].get("kind") != "common":
        fail(errors, "X0 common series is required")

    seen_ids: dict[str, dict] = {}
    seen_designations: dict[str, dict] = {}
    active_legacy: set[str] = set()
    active_opaque: set[str] = set()
    series_part_counts: Counter[str] = Counter()
    reserved_in_tier: Counter[str] = Counter()

    for index, part in enumerate(parts):
        where = f"parts[{index}]"
        if not isinstance(part, dict):
            fail(errors, f"{where}: expected object")
            continue
        pid = part.get("part_id")
        if not isinstance(pid, str) or not pid:
            fail(errors, f"{where}: missing part_id")
            continue
        where = f"part '{pid}'"
        missing = sorted(REQUIRED_FIELDS - set(part))
        if missing:
            fail(errors, f"{where}: missing fields {missing}")
            continue

        key = pid.lower()
        if key in seen_ids:
            fail(errors, f"duplicate part_id (case-insensitive): '{pid}' and '{seen_ids[key]['part_id']}'")
        seen_ids[key] = part

        scheme = part["id_scheme"]
        if scheme not in {"legacy", "opaque"}:
            fail(errors, f"{where}: invalid id_scheme {scheme!r}")
        status = part["status"]
        if status not in STATUSES:
            fail(errors, f"{where}: invalid status {status!r}")
        if scheme == "legacy":
            if not isinstance(pid, str) or not LEGACY_ID.fullmatch(pid):
                fail(errors, f"{where}: legacy part_id must match {LEGACY_ID.pattern}")
            if pid not in catalog:
                fail(errors, f"{where}: legacy ID is not present in CosmVesselPartCatalog.cpp")
            if status == "reserved":
                fail(errors, f"{where}: catalog IDs cannot be 'reserved'")
            if status == "active":
                active_legacy.add(pid)
            expected_category = catalog.get(pid, {}).get("category")
            if expected_category and part.get("legacy_category") != expected_category:
                fail(errors, f"{where}: legacy_category must be '{expected_category}'")
            if "legacy_category" in part and part["legacy_category"] not in {
                "Command", "FuelTank", "Engine", "Structure", "Wing", "Utility", "Science"
            }:
                fail(errors, f"{where}: unknown legacy_category {part['legacy_category']!r}")
        else:
            if not isinstance(pid, str) or not OPAQUE_ID.fullmatch(pid):
                fail(errors, f"{where}: new stock part IDs must be opaque lowercase cfp-NNNNNN")
            if pid in catalog:
                if status == "reserved":
                    fail(errors, f"{where}: catalog IDs cannot be 'reserved'")
                elif status == "active":
                    active_opaque.add(pid)
            elif status == "reserved":
                reserved_in_tier[part["series"]] += 1
            elif status == "active":
                fail(errors, f"{where}: active opaque ID is not present in CosmVesselPartCatalog.cpp")
            if "legacy_category" in part:
                fail(errors, f"{where}: opaque/reserved IDs must not carry legacy_category")

        manufacturer = part["manufacturer"]
        if manufacturer not in manufacturers:
            fail(errors, f"{where}: unknown manufacturer '{manufacturer}'")
        if not isinstance(manufacturer, str) or not MANUFACTURER.fullmatch(manufacturer):
            fail(errors, f"{where}: invalid manufacturer code")
        series_code = part["series"]
        if series_code not in series:
            fail(errors, f"{where}: unknown series '{series_code}'")
        else:
            if series[series_code].get("status") == "reserved" and status == "active":
                fail(errors, f"{where}: cannot be active in reserved series '{series_code}'")
            series_part_counts[series_code] += 1
        if part["part_type"] not in part_types:
            fail(errors, f"{where}: unknown part_type '{part['part_type']}'")
        if not isinstance(part["part_type"], str) or not PART_TYPE.fullmatch(part["part_type"]):
            fail(errors, f"{where}: invalid part_type code")
        if not isinstance(part["part_name"], str) or not PART_NAME.fullmatch(part["part_name"]):
            fail(errors, f"{where}: part_name must match {PART_NAME.pattern}")
        if not isinstance(part["variant"], str) or not VARIANT.fullmatch(part["variant"]):
            fail(errors, f"{where}: variant must match {VARIANT.pattern}")
        if not isinstance(part["revision"], str) or not REVISION.fullmatch(part["revision"]):
            fail(errors, f"{where}: revision must match {REVISION.pattern}")
        localized(part.get("display_name"), f"{where}.display_name", errors)

        if all(isinstance(part.get(k), str) for k in (
            "manufacturer", "series", "part_type", "part_name", "variant", "revision"
        )):
            expected = "-".join((
                part["manufacturer"], part["series"], part["part_type"],
                part["part_name"], part["variant"], part["revision"],
            ))
            if part["designation"] != expected:
                fail(errors, f"{where}: designation must be '{expected}', got '{part['designation']}'")
            if not DESIGNATION.fullmatch(part["designation"]):
                fail(errors, f"{where}: designation does not match naming grammar")
            dkey = part["designation"].lower()
            if dkey in seen_designations:
                fail(errors, f"duplicate designation '{part['designation']}'")
            seen_designations[dkey] = part

    catalog_ids = set(catalog)
    if active_legacy | active_opaque != catalog_ids:
        fail(errors, "active registry entries do not equal the current stock catalog")
        fail(errors, f"  missing from registry: {sorted(catalog_ids - active_legacy - active_opaque)}")
        fail(errors, f"  extra in registry: {sorted((active_legacy | active_opaque) - catalog_ids)}")

    for code in ("X5", "X6"):
        if reserved_in_tier[code] < 10:
            fail(errors, f"reserved tier '{code}' needs at least 10 reserved part IDs")
        identified = {
            (p["part_type"], p["part_name"])
            for p in parts
            if p.get("series") == code and p.get("status") == "reserved"
        }
        for required in (
            ("TNK", "TANK"), ("ENG", "ENGINE"), ("SEP", "CLAMPBAND"),
            ("FAI", "FAIRING"), ("AER", "NOSECONE"),
        ):
            if required not in identified:
                fail(errors, f"reserved tier '{code}' is missing {required[0]}/{required[1]}")

    if errors:
        print(f"FAIL ({len(errors)} errors)", file=sys.stderr)
        for message in errors:
            print(" -", message, file=sys.stderr)
        return 1

    opaque = [p for p in parts if p["id_scheme"] == "opaque"]
    reserved_opaque = [p for p in opaque if p["status"] == "reserved"]
    print(f"PASS: {len(parts)} identities = {len(active_legacy)} active legacy + "
          f"{len(active_opaque)} active opaque catalog parts + "
          f"{len(reserved_opaque)} reserved opaque parts ({len(seen_ids)} unique IDs)")
    print("series:", ", ".join(f"{s['code']}={s.get('nominal_diameter_m', 'common')}" for s in series_rows))
    print("parts per series:", dict(series_part_counts))
    print("reserved X5/X6:", {code: reserved_in_tier[code] for code in ("X5", "X6")})
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
