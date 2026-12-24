"""Validate the realistic engine_forge staging asset without Blender or UE."""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "Art" / "CF25R" / "engine_forge"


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
    doc, blob = load_glb(FOLDER / "engine_forge.glb")
    assert len(doc["meshes"]) == 1 and len(doc["nodes"]) == 1
    assert doc["nodes"][0]["name"] == "engine_forge"
    assert doc.get("materials") and len(doc["materials"]) <= 14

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

    # glTF is Y-up: X/Z are radial, Y is axial (+Y is the engine thrust/up axis).
    xs, ys, zs = zip(*points)
    for axis_name, values_, half in (("X", xs, 1.25), ("Y", ys, 1.6), ("Z", zs, 1.25)):
        lo, hi = min(values_), max(values_)
        assert lo >= -half - 0.0004 and hi <= half + 0.0004, (axis_name, lo, hi)
    assert abs(min(ys) - (-1.6)) < 0.0004 and abs(max(ys) - 1.6) < 0.0004, (min(ys), max(ys))
    assert max(math.hypot(x, z) for x, z in zip(xs, zs)) <= 1.2504
    assert triangles == mech["statistics"]["triangles"], (triangles, mech["statistics"]["triangles"])

    assert mech["part_id"] == "engine_forge" and mech["engine_class"] == "C2"
    assert mech["thrust_axis"] == [0.0, 0.0, 1.0]
    assert mech["nozzle_exit"]["z_m"] == -1.6
    assert mech["gimbal"]["tvc_actuators"] == 2
    assert mech["gimbal"]["tvc_azimuth_deg"] == [315.0, 45.0]
    assert mech["interfaces"]["upper_mount"]["bolts"] == 36
    assert len(mech["main_components"]) == 8
    for name in ("engine_forge.blend", "SM_engine_forge.fbx", "engine_forge.png",
                 "engine_forge_powerhead.png", "engine_forge_rear.png", "engine_forge_upper.png"):
        assert (FOLDER / name).stat().st_size > 100_000, name

    print(f"PASS: engine_forge envelope 2.5 x 3.2 m, {triangles} tris, "
          f"{len(doc['materials'])} material slots, C2 ORSC, 2 TVC actuators")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
