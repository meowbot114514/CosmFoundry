"""Validate the realistic pod_mk2 conical crew capsule staging asset without Blender or UE."""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "Art" / "CF25R" / "pod_mk2"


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
    doc, blob = load_glb(FOLDER / "pod_mk2.glb")
    assert len(doc["meshes"]) == 1 and len(doc["nodes"]) == 1
    assert doc["nodes"][0]["name"] == "pod_mk2"
    assert doc.get("materials") and len(doc["materials"]) <= 11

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

    # glTF is Y-up: X/Z are radial, Y is the capsule axial direction (+Y = docking/forward).
    xs, ys, zs = zip(*points)
    for axis_name, values_, half in (("X", xs, 1.25), ("Y", ys, 1.3), ("Z", zs, 1.25)):
        lo, hi = min(values_), max(values_)
        assert lo >= -half - 0.0004 and hi <= half + 0.0004, (axis_name, lo, hi)
    assert abs(min(ys) - (-1.3)) < 0.0004 and abs(max(ys) - 1.3) < 0.0004, (min(ys), max(ys))
    assert max(math.hypot(x, z) for x, z in zip(xs, zs)) <= 1.2504
    assert max(math.hypot(x, z) for x, z in zip(xs, zs)) >= 1.247
    assert triangles == mech["statistics"]["triangles"], (triangles, mech["statistics"]["triangles"])

    assert mech["part_id"] == "pod_mk2" and mech["designation"] == "MB-X3-CMD-CAPSULE-MK2-A"
    assert mech["crew_capacity"] == 3
    assert mech["top_node_m"] == [0.0, 0.0, 1.3] and mech["bottom_node_m"] == [0.0, 0.0, -1.3]
    assert mech["heat_shield"]["vertex_z_m"] == -1.3
    assert mech["heat_shield"]["rim_radius_m"] == 1.248
    assert len(mech["windows"]) == 4
    azis = sorted(w["azimuth_deg"] for w in mech["windows"])
    assert azis == [-135.0, -45.0, 45.0, 135.0], azis
    assert all(w["z_m"] == -0.08 and w["size_m"] == [0.29, 0.32] for w in mech["windows"])
    assert mech["window_layout"]["azimuth_deg"] == [-135.0, -45.0, 45.0, 135.0]
    assert "rcs_pods" not in mech, "RCS is assembled in-game and must not be part of the pod mesh"
    assert mech["cone_profile"]["base_radius_m"] == 1.175
    assert mech["cone_profile"]["shoulder_radius_m"] == 0.68
    assert mech["cone_profile"]["bay_radius_m"] == 0.62
    assert mech["forward_bay"]["outer_radius_m"] == 0.62
    assert mech["docking_system"]["collar_outer_radius_m"] == 0.69
    assert mech["docking_system"]["collar_z_m"] == [1.025, 1.145]
    assert mech["docking_system"]["petals"] == 3 and mech["docking_system"]["hatch_mechanism_top_z_m"] == 1.3
    assert mech["hatch"]["azimuth_deg"] == 90.0
    assert len(mech["main_components"]) == 6
    for name in ("pod_mk2.blend", "SM_pod_mk2.fbx", "pod_mk2.png", "pod_mk2_front.png",
                 "pod_mk2_top.png", "pod_mk2_rear.png", "pod_mk2_heat.png"):
        assert (FOLDER / name).stat().st_size > 100_000, name

    print(f"PASS: pod_mk2 3-crew capsule (no RCS), 2.5 x 2.6 m, {triangles} tris, "
          f"{len(doc['materials'])} material slots, 4 identical windows, 3 petals, blunt Orion-class profile")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
