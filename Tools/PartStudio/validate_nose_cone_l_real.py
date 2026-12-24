"""Validate the realistic nose_cone_l staging asset without Blender or UE."""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "Art" / "CF25R" / "nose_cone_l"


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
    doc, blob = load_glb(FOLDER / "nose_cone_l.glb")
    assert len(doc["meshes"]) == 1 and len(doc["nodes"]) == 1
    assert doc["nodes"][0]["name"] == "nose_cone_l"
    mats = doc.get("materials") or []
    assert len(mats) == 7 and all(m.get("name", "").startswith("MB.") for m in mats), \
        [m.get("name") for m in mats]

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

    # glTF is Y-up: X/Z are radial, Y is the axial direction (+Y = tip).
    xs, ys, zs = zip(*points)
    for axis_name, values_, half in (("X", xs, 1.25), ("Y", ys, 2.0), ("Z", zs, 1.25)):
        lo, hi = min(values_), max(values_)
        assert lo >= -half - 0.0005 and hi <= half + 0.0005, (axis_name, lo, hi)
    assert abs(min(ys) - (-2.0)) < 0.0005 and abs(max(ys) - 2.0) < 0.0005, (min(ys), max(ys))
    radial = [math.hypot(x, z) for x, z in zip(xs, zs)]
    assert 1.245 <= max(radial) <= 1.2505, max(radial)
    assert triangles == mech["statistics"]["triangles"], (triangles, mech["statistics"]["triangles"])

    assert mech["part_id"] == "nose_cone_l"
    assert mech["designation"] == "MB-X3-AER-NOSECONE-LG-A"
    assert mech["top_node_m"] == [0.0, 0.0, 2.0] and mech["bottom_node_m"] == [0.0, 0.0, -2.0]
    assert mech["envelope_m"] == {"diameter": 2.5, "height": 4.0}
    oml = mech["outer_mold_line"]
    assert oml["profile_type"].startswith("von Karman") and oml["length_m"] == 4.0
    assert oml["base_radius_m"] == 1.25 and oml["wall_thickness_m"] == 0.036
    assert abs(oml["fineness_ratio"] - 1.6) < 1e-9 and len(oml["sample_points_m"]) >= 8
    # Profile is monotonic: radius grows from the tip station toward the base.
    radii = [r for _, r in reversed(oml["sample_points_m"])]
    assert all(b >= a for a, b in zip(radii, radii[1:])), radii
    base = mech["base_interface"]
    assert base["z_m"] == [-2.0, -1.8] and base["radial_bolts"] == 36
    assert base["lifting_lugs"] == 4 and len(base["lug_azimuth_deg"]) == 4
    assert base["max_radius_m"] <= 1.25 and base["bolt_outer_radius_m"] <= 1.25
    assert mech["shell_structure"]["inner_ring_frames"] == 3
    assert mech["shell_structure"]["foundation_gussets"] == 8
    assert len(mech["shell_structure"]["access_hatches"]) == 2
    assert mech["tip_cap"]["screws"] == 6 and mech["tip_cap"]["lightning_diverter_strips"] == 4
    assert mech["tip_cap"]["z_m"][1] == 2.0
    assert mech["ports"]["static_ports"] == 4 and mech["ports"]["purge_vents"] == 2
    assert len(mech["main_components"]) == 7
    stats = mech["statistics"]
    assert len(stats["material_slots"]) == 7 and stats["editable_components"] >= 300
    assert 1.245 <= stats["max_radius_m"] <= 1.2505
    assert stats["z_min_m"] == -2.0 and stats["z_max_m"] == 2.0
    for name in ("nose_cone_l.blend", "SM_nose_cone_l.fbx", "nose_cone_l.png",
                 "nose_cone_l_rear.png", "nose_cone_l_tip.png", "nose_cone_l_detail.png",
                 "nose_cone_l_base.png"):
        assert (FOLDER / name).stat().st_size > 100_000, name

    print(f"PASS: nose_cone_l hollow von Karman nose cone, 2.5 x 4.0 m, {triangles} tris, "
          f"7 material slots, 36 base bolts / 3 inner ring frames")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
