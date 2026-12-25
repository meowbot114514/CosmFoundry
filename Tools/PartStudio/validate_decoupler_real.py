"""Validate the realistic decoupler_m staging asset without Blender or UE."""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "Art" / "CF25R" / "decoupler_m"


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
    doc, blob = load_glb(FOLDER / "decoupler_m.glb")
    assert len(doc["meshes"]) == 1 and len(doc["nodes"]) == 1
    assert doc["nodes"][0]["name"] == "decoupler_m"
    assert doc.get("materials") and len(doc["materials"]) <= 12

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

    # glTF is Y-up: X/Z are the radial plane, Y is the axial (part Z) direction.
    xs, ys, zs = zip(*points)
    for axis_name, values_, half in (("X", xs, 1.25), ("Y", ys, 0.225), ("Z", zs, 1.25)):
        lo, hi = min(values_), max(values_)
        assert lo >= -half - 0.0003 and hi <= half + 0.0003, (axis_name, lo, hi)
    assert abs(min(ys) + 0.225) < 0.0003 and abs(max(ys) - 0.225) < 0.0003, (min(ys), max(ys))
    assert max(max(abs(x) for x in xs), max(abs(y) for y in ys), max(abs(z) for z in zs)) <= 1.2503
    assert max(math.hypot(x, z) for x, z in zip(xs, zs)) >= 1.249, "radial envelope not reached"
    assert triangles == mech["statistics"]["triangles"], (triangles, mech["statistics"]["triangles"])

    assert mech["part_id"] == "decoupler_m"
    assert mech["separation_plane"]["z_m"] == 0.0
    assert mech["separation_plane"]["normal"] == [0.0, 0.0, 1.0]
    lock = mech["lock_state"]
    assert lock["clamp_shoes"] == 18 and lock["catchers"] == 8
    assert lock["tension_bolts"] == 2 and lock["separation_springs"] == 4
    assert len(mech["components"]) == 15
    assert [step["step"] for step in mech["release_sequence"]] == [1, 2, 3, 4, 5, 6]
    for name in ("decoupler_m.blend", "SM_decoupler_m.fbx", "decoupler_m.png", "decoupler_m_cbod.png", "decoupler_m_top.png"):
        assert (FOLDER / name).stat().st_size > 100_000, name

    print(f"PASS: decoupler_m envelope 2.5 x 0.45 m, {triangles} tris, "
          f"{len(doc['materials'])} material slots, {len(mech['components'])} mechanism groups")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
