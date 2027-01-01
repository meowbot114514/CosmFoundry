"""Audit catalog visual models against rigid-body (collision / mass) and aero specs.

For every catalog part (`CosmVesselPartCatalog.cpp` Seeds()):
  - read the CF25R GLB model (if any), compute part-frame bbox, convex hull
    volume / centroid / surface, and the three convex-hull silhouette areas;
  - compare with `FCosmPartPhysicsSpec` fields (SizeM, collision proxy, mass
    properties) and with the aero reference areas/class that
    `CosmVesselAero::BuildParts` derives from `AeroShape`.

Outputs:
  Art/CF25R/part_consistency_audit.json
  Art/CF25R/part_consistency_audit.csv
Run from the repository root:
  python Tools/PartStudio/audit_model_consistency.py
"""
from __future__ import annotations

import csv
import json
import math
import re
import struct
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np
from scipy.spatial import ConvexHull

ROOT = Path(__file__).resolve().parents[2]
VESSEL = ROOT / "Plugins/CosmVessel/Source/CosmVessel/Private"
ART = ROOT / "Art/CF25R"


def parse_seeds():
    src = (VESSEL / "CosmVesselPartCatalog.cpp").read_text(encoding="utf-8-sig")
    block = src[src.index("const TArray<FPartSeed>& Seeds()"):src.index("return Data;")]
    entries, buf, depth = [], None, 0
    for ln in block.splitlines():
        if buf is None and 'TEXT("' in ln and ln.strip().startswith("{"):
            buf = [ln]; depth = ln.count("{") - ln.count("}"); continue
        if buf is not None:
            buf.append(ln); depth += ln.count("{") - ln.count("}")
            if depth <= 0:
                entries.append("\n".join(buf)); buf = None
    seeds = []
    for e in entries:
        m = re.search(r'TEXT\("([^"]+)"\),\s*TEXT\("([^"]+)"\),\s*EPartCategory::(\w+),\s*ECosmPartShape::(\w+),\s*([0-9.]+),\s*FVector\(([^)]+)\)(.*)', e, re.S)
        if not m:
            continue
        pid, name, cat, shape, dry, dims, rest = m.groups()
        rest = re.sub(r"//.*", "", " ".join(rest.split())).replace("{", " ").replace("}", " ")
        parts = [p.strip() for p in re.split(r",(?![^()]*\))", rest) if p.strip()]

        def num(i, default=0.0):
            try:
                return float(parts[i])
            except Exception:
                return default

        def boo(i):
            try:
                return parts[i] == "true"
            except Exception:
                return False

        seeds.append({
            "id": pid, "name": name, "cat": cat, "shape": shape, "dims": [float(x) for x in dims.split(",")],
            "fuel": num(0), "thrust": num(1), "isp": num(2), "wing_area": num(3), "lift_coeff": num(4),
            "crew": num(5), "battery": num(6), "solar": num(7), "rcs": num(8), "science": num(9),
            "parachute": boo(10), "decoupler": boo(11), "strut": boo(12), "leg": boo(13),
            "cost": num(14), "fairing": boo(15), "chute_area": num(16), "crash": num(17, 8.0),
            "heatshield": boo(18)})
    return seeds


def frustum_parts():
    src = (VESSEL / "CosmVesselPartCatalog.cpp").read_text(encoding="utf-8-sig")
    return {m.group(1): float(m.group(2)) for m in re.finditer(
        r'PartId == TEXT\("([^"]+)"\)\)\s*\{\s*Part->Physics\.ConfigureFrustum\(([0-9.]+)\)', src)}


def glb_points(path: Path):
    raw = path.read_bytes()
    magic, version, length, size, kind = struct.unpack_from('<4sIII4s', raw)
    doc = json.loads(raw[20:20 + size])
    bin_len, bin_type = struct.unpack_from('<I4s', raw, 20 + size)
    blob = memoryview(raw)[28 + size:28 + size + bin_len]
    pts = []
    for mesh in doc['meshes']:
        for prim in mesh['primitives']:
            acc = doc['accessors'][prim['attributes']['POSITION']]
            view = doc['bufferViews'][acc['bufferView']]
            start = view.get('byteOffset', 0) + acc.get('byteOffset', 0)
            stride = view.get('byteStride', 12)
            for i in range(acc['count']):
                pts.append(struct.unpack_from('<3f', blob, start + i * stride))
    p = np.array(pts, dtype=np.float64)
    # glTF is Y-up: Blender (x, y, z) -> (x, z, -y); part frame is X width, Y depth, Z height/axis.
    return np.column_stack([p[:, 0], -p[:, 2], p[:, 1]])


def proj_area(pts, i, j):
    if len(pts) < 3:
        return 0.0
    try:
        return float(ConvexHull(pts[:, [i, j]]).volume)
    except Exception:
        return 0.0


def audit():
    frustum = frustum_parts()
    rows = []
    for s in parse_seeds():
        pid = s["id"]
        Dx, Dy, Dz = s["dims"]
        r = {k: s[k] for k in ("id", "name", "cat", "shape", "dims", "fuel", "thrust", "wing_area", "lift_coeff",
                               "parachute", "heatshield", "leg", "fairing")}
        r["engine"] = s["thrust"] > 0
        r["proxy"] = "Frustum" if pid in frustum else "Box"
        bFrustum = pid in frustum
        # aero class / reference areas (mirror CosmVesselAero::BuildParts)
        shape = s["shape"]
        bRound = shape not in ("Wing", "Cube", "Aircraft")
        bCone = shape == "Cone"
        bSharpCone = bCone and not r["engine"] and not r["parachute"] and not bFrustum
        if bFrustum:
            td = frustum[pid]
            ax, sx, sy = math.pi / 4 * Dx * Dy, 0.5 * (Dx + td) * Dz, 0.5 * (Dx + td) * Dz
            aclass = "frustum"
        else:
            ax = (math.pi / 4 if bRound else 1.0) * Dx * Dy
            sx, sy = Dy * Dz, Dx * Dz
            if shape == "Cone":
                sx = sy = 0.5 * Dy * Dz
            elif shape == "Sphere":
                sx, sy = math.pi / 4 * Dy * Dz, math.pi / 4 * Dx * Dz
            aclass = ("aircraft" if shape == "Aircraft" else
                      "sharp-cone" if bSharpCone else
                      "engine-blunt" if r["engine"] else
                      "parachute-blunt" if r["parachute"] else
                      "heatshield" if r["heatshield"] else
                      "sphere" if shape == "Sphere" else
                      "cube" if shape == "Cube" else
                      "wing" if shape == "Wing" else
                      "body-round" if shape == "Cylinder" else "other")
        r.update(aero_class=aclass, aero_axial_area=round(ax, 4), aero_sideX=round(sx, 4), aero_sideY=round(sy, 4))
        d = ART / pid
        glb = d / (pid + ".glb")
        if not d.exists() or not glb.exists():
            r["model"] = "procedural-fairing" if (s["fairing"] or pid.startswith("cfp-00004")) else "missing"
            rows.append(r); continue
        mech = json.loads((d / "mechanisms.json").read_text(encoding="utf-8-sig"))
        r["mech_size_m"] = mech.get("size_m")
        r["mech_envelope_m"] = mech.get("envelope_m") or mech.get("visual_envelope_m")
        pts = glb_points(glb)
        lo, hi = pts.min(axis=0), pts.max(axis=0)
        ext, center = hi - lo, (lo + hi) * 0.5
        r["model"] = "cf25r-glb"
        r["glb_ext"] = ext.round(4).tolist()
        r["glb_center"] = center.round(4).tolist()
        r["ext_ratio"] = [round(float(ext[i] / max(s["dims"][i], 1e-9)), 4) for i in range(3)]
        a_ax, a_sx, a_sy = proj_area(pts, 0, 1), proj_area(pts, 1, 2), proj_area(pts, 0, 2)
        r["sil_axial"], r["sil_sideX"], r["sil_sideY"] = round(a_ax, 4), round(a_sx, 4), round(a_sy, 4)
        r["ax_ratio"] = round(ax / a_ax, 3) if a_ax > 0 else None
        r["sideX_ratio"] = round(sx / a_sx, 3) if a_sx > 0 else None
        r["sideY_ratio"] = round(sy / a_sy, 3) if a_sy > 0 else None
        try:
            hull = ConvexHull(pts)
            r["hull_volume"] = round(float(hull.volume), 5)
            r["hull_area"] = round(float(hull.area), 4)
            tris = hull.simplices
            a, b, c = pts[tris[:, 0]], pts[tris[:, 1]], pts[tris[:, 2]]
            ref = pts[hull.vertices].mean(axis=0)
            v6 = np.abs(np.einsum("ij,ij->i", a - ref, np.cross(b - ref, c - ref)))
            cen = ((ref + a + b + c) / 4.0 * (v6[:, None] / 6.0)).sum(axis=0) / (v6.sum() / 6.0)
            r["hull_centroid"] = cen.round(4).tolist()
            r["com_z_frac"] = round(float(abs(cen[2]) / max(Dz, 1e-9)), 4)
        except Exception:
            r["hull_volume"] = None
            r["hull_centroid"] = None
        if bFrustum:
            td = frustum[pid]
            pv = math.pi / 12 * Dz * (Dx * Dx + Dx * td + td * td)
        else:
            pv = Dx * Dy * Dz
        r["proxy_volume"] = round(pv, 4)
        if r.get("hull_volume"):
            r["proxy_vs_hull"] = round(pv / r["hull_volume"], 3)
        # roundness & radial profile
        rxy = np.sqrt(pts[:, 0] ** 2 + pts[:, 1] ** 2)
        z = pts[:, 2]
        zmin, zmax = lo[2], hi[2]; hz = max(zmax - zmin, 1e-9)
        def rmax(a, b):
            m = (z >= zmin + a * hz) & (z <= zmin + b * hz)
            return float(rxy[m].max()) if m.any() else 0.0
        rb, rm, rt = rmax(0.02, 0.15), rmax(0.42, 0.58), rmax(0.85, 0.98)
        halfdiag = 0.5 * math.hypot(max(ext[0], 1e-9), max(ext[1], 1e-9))
        roundness = float(rxy.max() / max(halfdiag, 1e-9))
        r["roundness"] = round(roundness, 4)
        r["r_profile"] = [round(rb, 4), round(rm, 4), round(rt, 4)]
        if roundness > 0.88:
            vc = "box/cube" if ext[2] >= 0.45 * max(ext[0], ext[1]) else "flat plate/box"
        elif ext[2] < 0.35 * max(ext[0], ext[1]):
            vc = "flat round disk"
        elif rm > 0 and rb >= 0.88 * rm and rt >= 0.88 * rm:
            vc = "cylinder"
        elif rm > 0 and rb >= 0.85 * rm and rt < 0.8 * rm:
            vc = "cone/tapered"
        elif rm > 0 and rb < 0.85 * rm and rt < 0.85 * rm:
            vc = "sphere/capsule"
        elif rm > 0 and rb < 0.85 * rm and rt >= 0.85 * rm:
            vc = "inverted cone/bell"
        else:
            vc = "other round"
        r["visual_class"] = vc
        rows.append(r)

    def is_round(r):
        return r.get("model") == "cf25r-glb" and r.get("roundness", 1.0) < 0.88

    out = {
        "schema": "cosmfoundry.part_consistency_audit",
        "catalog_parts": len(rows),
        "counts": {
            "models": dict(Counter(r["model"] for r in rows)),
            "proxies": dict(Counter(r["proxy"] for r in rows)),
            "aero_classes": dict(Counter(r.get("aero_class", "procedural-fairing") for r in rows)),
            "round_visual_parts": sum(1 for r in rows if is_round(r)),
            "round_visual_box_proxy": sum(1 for r in rows if is_round(r) and r["proxy"] == "Box"),
            "com_z_gt_4pct": sum(1 for r in rows if r.get("com_z_frac", 0) > 0.04),
            "com_z_gt_10pct": sum(1 for r in rows if r.get("com_z_frac", 0) > 0.10),
        },
        "parts": rows,
    }
    glb_rows = [r for r in rows if r["model"] == "cf25r-glb" and r["id"] not in ("fairing_m", "f35a", "fa18d")]
    er = [x for r in glb_rows for x in r["ext_ratio"]]
    boxh = sorted(r["proxy_vs_hull"] for r in rows if r.get("proxy_vs_hull") and r["proxy"] == "Box" and r["id"] != "fairing_m")
    out["stats"] = {
        "glb_ext_ratio_min": min(er), "glb_ext_ratio_max": max(er),
        "box_proxy_hull_median": round(float(np.median(boxh)), 3),
        "box_proxy_hull_p90": round(float(np.percentile(boxh, 90)), 3),
        "box_proxy_hull_max": max(boxh),
        "box_proxy_hull_ge_1p5": sum(1 for v in boxh if v >= 1.5),
        "box_proxy_hull_ge_2": sum(1 for v in boxh if v >= 2.0),
    }
    json.dump(out, open(ART / "part_consistency_audit.json", "w"), indent=1)
    cols = ["id", "name", "cat", "shape", "model", "aero_class", "proxy", "dims", "glb_ext", "ext_ratio",
            "roundness", "visual_class", "proxy_volume", "hull_volume", "proxy_vs_hull",
            "aero_axial_area", "sil_axial", "ax_ratio", "aero_sideX", "sil_sideX", "sideX_ratio",
            "aero_sideY", "sil_sideY", "sideY_ratio", "hull_centroid", "com_z_frac",
            "wing_area", "lift_coeff", "r_profile"]
    with open(ART / "part_consistency_audit.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=cols, extrasaction="ignore")
        w.writeheader()
        for r in rows:
            w.writerow({k: (json.dumps(r.get(k)) if isinstance(r.get(k), (list, dict)) else r.get(k)) for k in cols})
    print("wrote", ART / "part_consistency_audit.json", "and .csv")
    print(json.dumps(out["counts"], ensure_ascii=False))
    print(json.dumps(out["stats"], ensure_ascii=False))
    return out


if __name__ == "__main__":
    audit()
