"""Validate the cfp-000049 Quad RCS Nozzle Block staging asset without Blender or UE."""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "Art" / "CF25R" / "cfp-000049"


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
    doc, blob = load_glb(FOLDER / "cfp-000049.glb")
    assert len(doc["meshes"]) == 1 and len(doc["nodes"]) == 1
    assert doc["nodes"][0]["name"] == "cfp-000049"
    mats = doc.get("materials") or []
    assert 1 <= len(mats) <= 13 and all(m["name"].startswith("MB.") for m in mats)
    assert mech["part_id"] == "cfp-000049" and mech["designation"] == "MB-X0-RCS-RCSBLOCK-QUAD4-A"

    points = []
    triangles = 0
    for prim in doc["meshes"][0]["primitives"]:
        attrs = prim["attributes"]
        pos = values(doc, blob, attrs["POSITION"])
        points.extend(pos)
        for key in ("POSITION", "NORMAL", "TEXCOORD_0"):
            rows = values(doc, blob, attrs[key])
            assert len(rows) == len(pos) and all(math.isfinite(x) for row in rows for x in row)
        indices = values(doc, blob, prim["indices"])
        assert max(indices)[0] < len(pos) and len(indices) % 3 == 0
        triangles += len(indices) // 3
    st = mech["statistics"]
    assert triangles == st["triangles"], (triangles, st["triangles"])
    assert len(mats) == len(st["material_slots"]) and set(m["name"] for m in mats) == set(st["material_slots"])

    xs, ys, zs = zip(*points)
    dims = (max(xs) - min(xs), max(ys) - min(ys), max(zs) - min(zs))
    env = mech["envelope_m"]
    exp = (env["x_depth"], env["z_height"], env["y_width"])  # glTF Y-up: X, Z, -Y
    for got, want in zip(dims, exp):
        assert abs(got - want) < 0.01, (dims, exp)

    th = mech["thrusters"]
    assert len(th) == 4 and all(t["cant_outboard_deg"] == 35.0 and t["thrust_n"] == 220.0 for t in th)
    assert [t["fires"] for t in th] == ["+Z", "-Z", "+Y", "-Y"]
    assert mech["mount"]["bolts"] == 4 and mech["mount"]["dowel_pins"] == 2
    assert isinstance(mech["propellant"]["isolated_by"], str)
    for name in ("cfp-000049.blend", "SM_cfp-000049.fbx", "cfp-000049.png", "cfp-000049_nozzle.png",
                 "cfp-000049_mount.png", "cfp-000049_top.png"):
        assert (FOLDER / name).stat().st_size > 100_000, name
    assert (FOLDER / "SM_cfp-000049.fbx").read_bytes()[:18] == b"Kaydara FBX Binary"
    print(f"PASS: cfp-000049 Quad RCS Nozzle Block, {triangles} tris, {len(mats)} materials, "
          f"{st['editable_components']} components, envelope {dims[0]:.4f} x {dims[2]:.4f} x {dims[1]:.4f} m")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
