"""Validate the batch-2 CF25R staging assets (M1 structure quartet + ATL-1 (cfp-000048) telescopic leg).

Parts:
  cfp-000002 2.5 m Payload Attach Fitting (PAF)
  cfp-000004 2.5 m Interstage Adapter
  cfp-000005 2.5 m Boattail
  cfp-000006 2.5 m Class Grid Fin
  cfp-000048 ATL-1 Adjustable Telescopic Landing Leg (telescopic, adjustable oblique angle; deployed inspection pose)

Run from the art worktree root:  python Tools\\PartStudio\\validate_batch2_real.py
"""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "Art" / "CF25R"


def load_glb(path: Path):
    raw = path.read_bytes()
    magic, version, length, size, kind = struct.unpack_from("<4sIII4s", raw)
    assert (magic, version, length, kind) == (b"glTF", 2, len(raw), b"JSON"), path
    doc = json.loads(raw[20:20 + size])
    blob = memoryview(raw)[28 + size:]
    assert len(blob) >= doc["buffers"][0]["byteLength"], path
    return doc, blob


def values(doc, blob, index):
    accessor = doc["accessors"][index]
    view = doc["bufferViews"][accessor["bufferView"]]
    width = {"SCALAR": "", "VEC2": "2", "VEC3": "3", "VEC4": "4"}[accessor["type"]]
    fmt = "<" + width + {5123: "H", 5125: "I", 5126: "f"}[accessor["componentType"]]
    stride = view.get("byteStride", struct.calcsize(fmt))
    start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    return [struct.unpack_from(fmt, blob, start + i * stride) for i in range(accessor["count"])]


def check_part(part_id, expect, renders):
    folder = BASE / part_id
    mech = json.loads((folder / "mechanisms.json").read_text(encoding="utf-8"))
    glb = folder / (part_id + ".glb")
    fbx = folder / ("SM_" + part_id + ".fbx")
    assert glb.exists() and fbx.exists() and (folder / (part_id + ".blend")).exists(), part_id
    assert fbx.read_bytes()[:18] == b"Kaydara FBX Binary", (part_id, "fbx signature")
    assert (folder / (part_id + ".blend")).stat().st_size > 100_000, part_id

    doc, blob = load_glb(glb)
    assert len(doc["meshes"]) == 1 and len(doc["nodes"]) == 1, part_id
    assert doc["nodes"][0]["name"] == part_id, (part_id, doc["nodes"][0]["name"])
    mats = doc.get("materials") or []
    assert 1 <= len(mats) <= 13, (part_id, len(mats))
    assert all(m["name"].startswith("MB.") for m in mats), (part_id, [m["name"] for m in mats])
    assert mech["part_id"] == part_id and mech["designation"] == expect["designation"], part_id

    points = []
    triangles = 0
    for primitive in doc["meshes"][0]["primitives"]:
        attrs = primitive["attributes"]
        pos = values(doc, blob, attrs["POSITION"])
        points.extend(pos)
        for key in ("POSITION", "NORMAL", "TEXCOORD_0"):
            rows = values(doc, blob, attrs[key])
            assert len(rows) == len(pos), (part_id, key)
            assert all(math.isfinite(x) for row in rows for x in row), (part_id, key)
        indices = values(doc, blob, primitive["indices"])
        assert max(indices)[0] < len(pos) and len(indices) % 3 == 0, part_id
        triangles += len(indices) // 3
    st = mech["statistics"]
    assert triangles == st["triangles"], (part_id, triangles, st["triangles"])
    assert len(mats) == len(st["material_slots"]), part_id
    assert set(m["name"] for m in mats) == set(st["material_slots"]), part_id

    xs, ys, zs = zip(*points)
    dims = (max(xs) - min(xs), max(ys) - min(ys), max(zs) - min(zs))
    tol = 0.003
    if expect["kind"] == "axisym":
        radial = [math.hypot(x, z) for x, z in zip(xs, zs)]
        env = mech["envelope_m"]
        assert max(radial) <= env["diameter"] / 2 + 0.001, (part_id, max(radial))
        assert max(radial) >= env["diameter"] / 2 - 0.006, (part_id, max(radial))
        assert abs(min(ys) + env["height"] / 2) < 0.001 and abs(max(ys) - env["height"] / 2) < 0.001, (part_id, min(ys), max(ys))
    else:
        env = mech["envelope_m"]
        if expect["kind"] == "bbox_yup":
            # glTF Y-up mapping from Blender (X, Y, Z) -> (X, Z, -Y)
            exp_dims = [env[expect["dims"][0]], env[expect["dims"][1]], env[expect["dims"][2]]]
        else:
            exp_dims = None
        if exp_dims:
            for got, want in zip(dims, exp_dims):
                assert abs(got - want) < 0.01, (part_id, dims, exp_dims)

    for fn in ([part_id] + [part_id + r for r in renders]):
        p = folder / (fn + ".png")
        assert p.exists() and p.stat().st_size > 80_000, (part_id, fn)
    extra = {k: mech[k] for k in expect.get("keys", [])}
    print(f"PASS {part_id:15s} tris={triangles:6d} slots={len(mats):2d} comps={st['editable_components']:3d} "
          f"max_r={st['max_radius_m']:.4f} dims=({dims[0]:.3f},{dims[1]:.3f},{dims[2]:.3f}) {expect['label']}")
    return mech


def main():
    paf = check_part("cfp-000002", {"designation": "MB-X3-PAY-PAF-PAF25-A", "kind": "axisym",
                                      "label": "PAF 2.5 x 0.45 m"},
                     ["_top", "_base", "_detail"])
    assert paf["interfaces"]["lower_mating_ring"]["bolts"] == 36
    assert paf["interfaces"]["upper_marman_ring"]["bolts"] == 24
    assert paf["interfaces"]["upper_marman_ring"]["separation_pushers"] == 4
    assert paf["interfaces"]["cone"]["stringers"] == 16

    istg = check_part("cfp-000004", {"designation": "MB-X3-STR-INTERSTAGE-IS25-A", "kind": "axisym",
                                      "label": "Interstage 2.5 x 1.20 m"},
                      ["_interior", "_door", "_base"])
    assert istg["separation_plane"]["z_m"] == -0.6
    assert istg["separation_plane"]["spring_pushers"] == 8 and istg["separation_plane"]["guide_pins"] == 4
    assert len(istg["structure"]["open_bays"]) == 2 and len(istg["structure"]["access_door_bays"]) == 2
    assert istg["structure"]["longerons"]["count"] == 8
    assert istg["structure"]["thrust_plate"]["radial_gussets"] == 8
    assert istg["structure"]["thrust_plate"]["mount_bolts"] == 16

    boat = check_part("cfp-000005", {"designation": "MB-X3-STR-BOATTAIL-BT25-A", "kind": "axisym",
                                      "label": "Boattail 2.5 x 0.90 m"},
                      ["_rear", "_front", "_base"])
    cuts = boat["tvc_clearance_cutouts"]
    assert [c["center_az_deg"] for c in cuts] == [45.0, 315.0] and all(c["width_deg"] == 56.0 for c in cuts)
    assert boat["interfaces"]["top_ring"]["bolts"] == 32
    assert len(boat["vents"]["louver_sets_az_deg"]) == 4 and len(boat["vents"]["drain_ports_az_deg"]) == 4

    fin = check_part("cfp-000006", {"designation": "MB-X3-AER-GRIDFIN-GF25-A", "kind": "bbox_yup",
                                     "dims": ["x_thickness", "z_chord", "y_span"],
                                     "label": "Grid Fin 0.32 x 1.58 x 1.12 m"},
                     ["_inboard", "_hinge", "_edge"])
    assert fin["fin"]["lattice_cells"] == [5, 5]
    assert fin["fin"]["hinge_bearings"] == 2 and fin["actuator"]["mounting_bolts"] == 4

    leg = check_part("cfp-000048", {"designation": "MB-X0-REC-LEG-ATL1-A", "kind": "bbox_yup",
                                         "dims": ["deployed_x_width", "deployed_z_height", "deployed_y_depth"],
                                         "label": "ATL-1 telescopic leg (24 deg oblique, deployed)"},
                     ["_angle", "_foot", "_trim"])
    assert leg["tilt"]["deployed_oblique_angle_deg"] == 24.0
    assert leg["tilt"]["adjustable_index_angles_deg"] == [9.0, 14.0, 19.0, 24.0, 29.0, 34.0, 39.0, 44.0]
    assert leg["telescoping"]["stages"] == 2 and leg["foot"]["gimbal_links"] == 3
    assert leg["foot"]["pad_diameter_m"] == 0.50 and leg["envelope_m"]["stowed_catalog_m"] == [0.5, 0.5, 2.8]

    print("PASS: batch2 staging assets (4 structure parts + cfp-000048 leg) validated")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
