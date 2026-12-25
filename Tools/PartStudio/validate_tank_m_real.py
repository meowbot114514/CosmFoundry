"""Validate the realistic tank_m staging asset without Blender or UE."""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "Art" / "CF25R" / "tank_m"


def load_glb(path: Path):
    raw = path.read_bytes()
    magic, version, length, size, kind = struct.unpack_from("<4sIII4s", raw)
    assert (magic, version, length, kind) == (b"glTF", 2, len(raw), b"JSON")
    doc = json.loads(raw[20:20 + size])
    blob = memoryview(raw)[28 + size:]
    assert len(blob) >= doc["buffers"][0]["byteLength"]
    return doc, blob


def values(doc, blob, index):
    accessor = doc["accessors"][index]
    view = doc["bufferViews"][accessor["bufferView"]]
    width = {"SCALAR": "", "VEC2": "2", "VEC3": "3", "VEC4": "4"}[accessor["type"]]
    fmt = "<" + width + {5123: "H", 5125: "I", 5126: "f"}[accessor["componentType"]]
    stride = view.get("byteStride", struct.calcsize(fmt))
    start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    return [struct.unpack_from(fmt, blob, start + i * stride) for i in range(accessor["count"])]


def main() -> int:
    mech = json.loads((FOLDER / "mechanisms.json").read_text(encoding="utf-8"))
    doc, blob = load_glb(FOLDER / "tank_m.glb")
    assert len(doc["meshes"]) == 1 and len(doc["nodes"]) == 1
    assert doc["nodes"][0]["name"] == "tank_m"
    assert doc.get("materials") and len(doc["materials"]) <= 10

    points = []
    triangles = 0
    for primitive in doc["meshes"][0]["primitives"]:
        attrs = primitive["attributes"]
        pos = values(doc, blob, attrs["POSITION"])
        points.extend(pos)
        for key in ("POSITION", "NORMAL", "TEXCOORD_0"):
            rows = values(doc, blob, attrs[key])
            assert len(rows) == len(pos)
            assert all(math.isfinite(x) for row in rows for x in row)
        if "TANGENT" in attrs:
            rows = values(doc, blob, attrs["TANGENT"])
            assert len(rows) == len(pos) and all(math.isfinite(x) for row in rows for x in row)
        indices = values(doc, blob, primitive["indices"])
        assert max(indices)[0] < len(pos) and len(indices) % 3 == 0
        triangles += len(indices) // 3

    # glTF is Y-up: X/Z are radial, Y is the tank axial direction (+Y = LOX / forward).
    xs, ys, zs = zip(*points)
    for axis_name, values_, half in (("X", xs, 1.25), ("Y", ys, 3.0), ("Z", zs, 1.25)):
        lo, hi = min(values_), max(values_)
        assert lo >= -half - 0.0005 and hi <= half + 0.0005, (axis_name, lo, hi)
    assert abs(min(ys) - (-3.0)) < 0.0005 and abs(max(ys) - 3.0) < 0.0005, (min(ys), max(ys))
    radial = [math.hypot(x, z) for x, z in zip(xs, zs)]
    assert max(radial) <= 1.2505 and max(radial) >= 1.245, max(radial)
    assert triangles == mech["statistics"]["triangles"], (triangles, mech["statistics"]["triangles"])

    assert mech["part_id"] == "tank_m" and mech["designation"] == "MB-X3-TNK-TANK-M6-A"
    assert mech["top_node_m"] == [0.0, 0.0, 3.0] and mech["bottom_node_m"] == [0.0, 0.0, -3.0]
    assert mech["propellant_layout"]["common_bulkhead_station_z_m"] == -0.3
    assert mech["propellant_layout"]["oxidizer"] == "LOX" and mech["propellant_layout"]["fuel"] == "RP-1"
    top = mech["interfaces"]["top_ring"]
    bot = mech["interfaces"]["bottom_ring"]
    assert top["bolts"] == 32 and bot["bolts"] == 32
    assert top["outer_radius_m"] == 1.242 and bot["outer_radius_m"] == 1.242
    assert top["top_face_z_m"] == 3.0 and bot["bottom_face_z_m"] == -3.0
    assert mech["interfaces"]["lox_downcomer"]["azimuth_deg"] == 38.0
    assert len(mech["main_components"]) == 7
    for name in ("tank_m.blend", "SM_tank_m.fbx", "tank_m.png", "tank_m_common.png",
                 "tank_m_top.png", "tank_m_rear.png"):
        assert (FOLDER / name).stat().st_size > 100_000, name

    print(f"PASS: tank_m LOX/RP-1 common-bulkhead tank, 2.5 x 6.0 m, {triangles} tris, "
          f"{len(doc['materials'])} material slots, common bulkhead z=-0.30 m")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
