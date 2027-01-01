"""Extract real aerodynamic component geometry for the F/A-18D from source meshes.

For each of the 38 CosmFA18DAirframe components this derives, in part metres
(+X up, +Y right span, +Z nose):

  * points: actual source-mesh vertices (or convex-hull vertices) belonging to
    the component (animated control surfaces use their real meshes)
  * orientation: a neutral local lifting frame (normal, span, chord) with sweep
    fitted from the actual chord-mid line (or a 20 deg canted fin frame); the
    body components keep the component-frame identity orientation
  * size: oriented bounding-box extents in the local frame
  * center: real aerodynamic reference point.  Lifting surfaces use the
    area-weighted 25%-chord line of the real planform; bodies use the OBB centre.

The hand-placed axis-aligned boxes in generate_fa18d_airframe_table.py are
replaced by these values; the calibrated areas / drag shares stay unchanged.

Run: python Tools/PartStudio/extract_fa18d_aero_geometry.py
"""
from __future__ import annotations

import json
import math
import re
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
DETAIL_JSON = ROOT / "Art/CF25R/fa18d/work/fa18d_detailed.json"
DETAIL_NPZ = ROOT / "Art/CF25R/fa18d/work/fa18d_detailed.npz"
HULLS_JSON = ROOT / "Art/CF25R/fa18d/fa18d_collision_hulls.json"
INL = ROOT / "Plugins/CosmVessel/Source/CosmVessel/Private/CosmFA18DAirframe.inl"
OUT = ROOT / "Art/CF25R/fa18d/fa18d_aero_components.json"

LIFTING_KINDS = {"Wing", "Flap", "Aileron", "Slat", "Stabilator"}
FIN_KINDS = {"VerticalTail", "Rudder"}
HORIZONTAL_LIFT = {"Wing", "Flap", "Aileron", "Slat", "Stabilator", "LERX"}
FIN_CANT_DEG = 20.0


def load_coefficients():
    """Read the existing coefficient rows so calibrated values are untouched."""
    text = INL.read_text(encoding="utf-8")
    pat = re.compile(
        r'\{\s*TEXT\("(?P<name>[^"]+)"\)\s*,\s*ECosmAirframeComponent::(?P<kind>\w+)\s*,'
        r'\s*\{(?P<ctr>[^}]+)\}\s*,\s*\{(?P<size>[^}]+)\}\s*,(?P<rest>[^\n]+)\},'
    )
    out = []
    for m in pat.finditer(text):
        vals = [v.strip() for v in m.group("rest").split(",")]
        # area, side, drag, wave, vortex, control, fold, gear, hook[, oriented]
        ctr = [float(v.strip()) for v in m.group("ctr").split(",")]
        out.append({
            "name": m.group("name"), "kind": m.group("kind"),
            "calibrated_center": ctr,
            "area": float(vals[0]), "side": float(vals[1]), "drag": float(vals[2]),
            "wave": float(vals[3]), "vortex": float(vals[4]), "control": float(vals[5]),
            "fold": vals[6] == "true", "gear": vals[7] == "true", "hook": vals[8] == "true",
        })
    if len(out) != 38:
        raise RuntimeError(f"expected 38 rows in {INL}, got {len(out)}")
    return out


def quat_from_matrix(R):
    """Rotation matrix (columns local axes in part frame) -> UE FQuat (x,y,z,w)."""
    tr = float(np.trace(R))
    if tr > 0.0:
        s = math.sqrt(tr + 1.0) * 2.0
        w = 0.25 * s
        x = (R[2, 1] - R[1, 2]) / s
        y = (R[0, 2] - R[2, 0]) / s
        z = (R[1, 0] - R[0, 1]) / s
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2.0
        w = (R[2, 1] - R[1, 2]) / s
        x = 0.25 * s
        y = (R[0, 1] + R[1, 0]) / s
        z = (R[0, 2] + R[2, 0]) / s
    elif R[1, 1] > R[2, 2]:
        s = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2.0
        w = (R[0, 2] - R[2, 0]) / s
        x = (R[0, 1] + R[1, 0]) / s
        y = 0.25 * s
        z = (R[1, 2] + R[2, 1]) / s
    else:
        s = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2.0
        w = (R[1, 0] - R[0, 1]) / s
        x = (R[0, 2] + R[2, 0]) / s
        y = (R[1, 2] + R[2, 1]) / s
        z = 0.25 * s
    q = np.array([x, y, z, w], float)
    q /= np.linalg.norm(q)
    if q[3] < 0.0:
        q = -q
    return q


def mirror_matrix():
    return np.diag([1.0, -1.0, 1.0])


def sweep_slope_zmid(y, z, nbins=12):
    """Fit d(z_chord_mid)/dy from the actual planform (robust to thickness)."""
    y = np.asarray(y, float); z = np.asarray(z, float)
    edges = np.linspace(y.min(), y.max(), nbins + 1)
    ys, zs = [], []
    for i in range(nbins):
        m = (y >= edges[i]) & (y <= edges[i + 1])
        if np.count_nonzero(m) < 8:
            continue
        ys.append(0.5 * (edges[i] + edges[i + 1]))
        zs.append(0.5 * (z[m].min() + z[m].max()))
    if len(ys) < 3:
        return 0.0
    k = float(np.polyfit(np.asarray(ys), np.asarray(zs), 1)[0])
    return float(np.clip(k, -1.5, 1.5))


def horizontal_frame(pts):
    """Right-handed neutral frame: +X normal, +Y span (body +Y), +Z chord."""
    k = sweep_slope_zmid(pts[:, 1], pts[:, 2])
    span = np.array([0.0, 1.0, k]); span /= np.linalg.norm(span)
    normal = np.array([1.0, 0.0, 0.0])
    chord = np.cross(normal, span); chord /= np.linalg.norm(chord)
    return np.column_stack([normal, span, chord])


def fin_frame(pts, side):
    """Canted vertical-fin frame: +Y along fin height (20 deg cant) + sweep, +Z chord."""
    a = math.radians(FIN_CANT_DEG)
    e_h = np.array([math.cos(a), side * math.sin(a), 0.0])
    u = pts @ e_h
    k = sweep_slope_zmid(u, pts[:, 2])
    span = e_h + k * np.array([0.0, 0.0, 1.0]); span /= np.linalg.norm(span)
    ez = np.array([0.0, 0.0, 1.0])
    normal = np.cross(span, ez); normal /= np.linalg.norm(normal)
    chord = np.cross(normal, span); chord /= np.linalg.norm(chord)
    return np.column_stack([normal, span, chord])


def obb_from_points(pts, R):
    c0 = pts.mean(0)
    loc = (pts - c0) @ R
    lo, hi = loc.min(0), loc.max(0)
    center_local = 0.5 * (lo + hi)
    center = c0 + R @ center_local
    size = hi - lo
    return center, size, c0


def quarter_chord_center(pts, R, qc_frac=0.25, nbins=14):
    """Area-weighted quarter-chord point of the real planform in local frame."""
    c0 = pts.mean(0)
    loc = (pts - c0) @ R
    y = loc[:, 1]; z = loc[:, 2]; x = loc[:, 0]
    edges = np.linspace(y.min(), y.max(), nbins + 1)
    weights, ycs, zcs, xcs = [], [], [], []
    for i in range(nbins):
        m = (y >= edges[i]) & (y <= edges[i + 1])
        if np.count_nonzero(m) < 12:
            continue
        z_le = float(np.percentile(z[m], 99.5))
        z_te = float(np.percentile(z[m], 0.5))
        chord = max(z_le - z_te, 1e-3)
        dy = float(edges[i + 1] - edges[i])
        w = chord * dy
        z_qc = z_le - qc_frac * chord
        weights.append(w); ycs.append(0.5 * (edges[i] + edges[i + 1]))
        zcs.append(z_qc); xcs.append(float(np.median(x[m])))
    if not weights:
        return c0 + R @ np.array([0.0, 0.0, 0.0])
    w = np.asarray(weights)
    y_qc = float(np.sum(w * np.asarray(ycs)) / np.sum(w))
    z_qc = float(np.sum(w * np.asarray(zcs)) / np.sum(w))
    x_qc = float(np.sum(w * np.asarray(xcs)) / np.sum(w))
    return c0 + R @ np.array([x_qc, y_qc, z_qc])


def cross_sections_from_quarter_chord(pts, R, qc_frac=0.25, nbins=14):
    """Diagnostics: estimated planform area and mean chord from actual points."""
    loc = (pts - pts.mean(0)) @ R
    y = loc[:, 1]; z = loc[:, 2]
    edges = np.linspace(y.min(), y.max(), nbins + 1)
    area = 0.0; chords = []
    for i in range(nbins):
        m = (y >= edges[i]) & (y <= edges[i + 1])
        if np.count_nonzero(m) < 12:
            continue
        c = max(float(np.percentile(z[m], 99.5) - np.percentile(z[m], 0.5)), 0.0)
        area += c * float(edges[i + 1] - edges[i])
        chords.append(c)
    return float(area), float(np.mean(chords)) if chords else 0.0


def main():
    coef = load_coefficients()
    kind_of = {c["name"]: c["kind"] for c in coef}
    det = json.loads(DETAIL_JSON.read_text(encoding="utf-8"))
    z = np.load(DETAIL_NPZ)
    V = z["verts"].astype(float)
    # Art frame (x right, y aft, z up) -> part frame (+X up, +Y right, +Z nose)
    cen = np.array([-2.384185791015625e-07, -0.0017237663269042969, 2.330001351005348])
    P = np.column_stack([V[:, 2] - cen[2], V[:, 0] - cen[0], -(V[:, 1] - cen[1])])
    hulls = {h["name"]: np.asarray(h["vertices"], float)
             for h in json.loads(HULLS_JSON.read_text(encoding="utf-8"))["hulls"]}

    def pts_where(pred):
        parts = [P[o["v0"]:o["v0"] + o["verts"]] for o in det["objects"] if pred(o)]
        if not parts:
            raise RuntimeError("empty point selection")
        return np.vstack(parts)

    def by_names(*names):
        wanted = set(names)
        return pts_where(lambda o: o["name"] in wanted)

    # ---------------- point sets for the right-hand / centreline components ----------------
    pts = {}
    # fuselage sections: real external mold-line / skin / canopy-trim points split by station
    body_cols = ("01  ", "12  ", "14  ", "15  ", "03C ", "16  ", "07  ", "08  ")
    body_parts = []
    for o in det["objects"]:
        if not any(o["collection"].startswith(c) for c in body_cols):
            continue
        if o["name"].startswith(("Hook", "Ladder", "Canopy.")):
            continue
        if o["name"].startswith(("Bay.", "Brake.", "Antenna")):
            continue
        body_parts.append(P[o["v0"]:o["v0"] + o["verts"]])
    PB = np.vstack(body_parts)
    # remove footprints of wings/intakes/LEX from the body cloud by lateral limits per station
    station = [
        ("FuselageNose", 5.45, 99.0), ("FuselageCockpit", 1.20, 5.45),
        ("FuselageCenter", -2.80, 1.20), ("FuselageAft", -99.0, -2.80),
    ]
    for name, lo, hi in station:
        m = (PB[:, 2] >= lo) & (PB[:, 2] < hi)
        pts[name] = PB[m]

    # right-hand components (left derived by exact mirroring)
    side = "R"; sl = ".R"
    def in_wing(o):
        col = o["collection"].strip()
        return col.startswith("04") and col.endswith(side)

    pts["LEXR"] = hulls["LEXR"]
    pts["IntakeR"] = hulls["IntakeR"]
    pts["NozzleR"] = hulls["NozzleR"]
    pts["WingInnerR"] = by_names(f"Wing.Inner{sl}", f"Hardware.Wing.Inner{sl}")
    pts["WingOuterR"] = by_names(f"Wing.Outer{sl}", f"Hardware.Wing.Outer{sl}")
    pts["FlapR"] = pts_where(lambda o: in_wing(o) and "Flap" in o["name"])
    pts["AileronR"] = pts_where(lambda o: in_wing(o) and "Aileron" in o["name"])
    pts["SlatInnerR"] = pts_where(lambda o: in_wing(o) and "LE.Inner" in o["name"])
    pts["SlatOuterR"] = pts_where(lambda o: in_wing(o) and "LE.Outer" in o["name"])
    pts["StabilatorR"] = by_names(f"Stabilator{sl}", f"Hardware.Stabilator{sl}")
    pts["VerticalTailR"] = pts_where(lambda o: o["collection"].startswith("05") and
                                     (o["name"].startswith(f"Fin.{side}") or o["name"].startswith(f"Fin.Cap.{side}")
                                      or o["name"] == f"Hardware.Fin.{side}" or o["name"] == f"Hardware.Fin.Cap.{side}"))
    pts["RudderR"] = by_names(f"Rudder{sl}", f"Hardware.Rudder{sl}")
    pts["PylonCenter"] = by_names("Pylon.Center")
    pts["PylonInboardR"] = by_names("Pylon.Inboard.R", "Pylon.Cheeks.Inboard.R")
    pts["PylonOutboardR"] = by_names("Pylon.Outboard.R", "Pylon.Cheeks.Outboard.R")
    pts["PylonTipR"] = by_names("Pylon.Tip.R", "Wingtip.Trim.R")
    pts["SpeedBrake"] = by_names("Brake.Dorsal")
    pts["LandingGear"] = pts_where(lambda o: (
        ((o["collection"].startswith("10") or o["collection"].startswith("11"))
         and not o["name"].startswith("Bay"))
        or (o["collection"].startswith("17") and o["name"].startswith("Strut"))
    ))
    pts["ArrestingHook"] = by_names("Hook", "Hook.Grip")

    # ---------------- frames / centres / sizes ----------------
    comps = []
    by_name = {}
    for c in coef:
        name, kind = c["name"], c["kind"]
        if name in pts:
            pass
        elif name.endswith("L"):
            # derived from the mirrored right-side point set below
            continue
        else:
            raise RuntimeError(f"no point set for {name}")
        Q = pts[name]
        if kind in HORIZONTAL_LIFT:
            R = horizontal_frame(Q)
        elif kind in FIN_KINDS:
            R = fin_frame(Q, +1)
        else:
            R = np.eye(3)
        geo_c, size, _ = obb_from_points(Q, R)
        if kind in LIFTING_KINDS or kind in FIN_KINDS:
            aero_c = quarter_chord_center(Q, R)
            frame_kind = "fin" if kind in FIN_KINDS else "lifting"
        else:
            aero_c = geo_c
            frame_kind = "body"
        # centreline components: enforce exact y=0 symmetry
        if name in ("FuselageNose", "FuselageCockpit", "FuselageCenter", "FuselageAft",
                    "PylonCenter", "SpeedBrake", "LandingGear", "ArrestingHook"):
            aero_c[1] = 0.0; geo_c[1] = 0.0
        q = quat_from_matrix(R)
        planform_area, mean_chord = cross_sections_from_quarter_chord(Q, R)
        rec = dict(c)
        rec.update({
            "center": [round(float(v), 4) for v in aero_c],
            "aero_center_calibrated": list(c["calibrated_center"]),
            "geometry_center": [round(float(v), 4) for v in geo_c],
            "size": [round(float(v), 4) for v in size],
            "orientation": [round(float(v), 7) for v in q],
            "frame_kind": frame_kind,
            "vertex_count": int(len(Q)),
            "estimated_planform_area_m2": round(planform_area, 3),
            "estimated_mean_chord_m": round(mean_chord, 3),
        })
        comps.append(rec); by_name[name] = rec

    # left mirror
    M = mirror_matrix()
    for name in [c["name"] for c in coef]:
        if not name.endswith("L") or name in by_name:
            continue
        base = name[:-1] + "R"
        if base not in by_name:
            raise RuntimeError(f"missing right counterpart for {name}")
        r = by_name[base]
        Rq = r["orientation"]
        # quaternion -> matrix
        x, y, zq, w = Rq
        Rm = np.array([
            [1 - 2 * (y * y + zq * zq), 2 * (x * y - zq * w), 2 * (x * zq + y * w)],
            [2 * (x * y + zq * w), 1 - 2 * (x * x + zq * zq), 2 * (y * zq - x * w)],
            [2 * (x * zq - y * w), 2 * (y * zq + x * w), 1 - 2 * (x * x + y * y)],
        ])
        Rl = M @ Rm @ M
        ql = quat_from_matrix(Rl)
        c = r["center"]; gc = r["geometry_center"]
        rec = {k: r[k] for k in ("kind", "area", "side", "drag", "wave", "vortex",
                                 "control", "fold", "gear", "hook")}
        cc = r["aero_center_calibrated"]
        rec.update({
            "name": name,
            "center": [c[0], round(-c[1], 4), c[2]],
            "aero_center_calibrated": [cc[0], round(-cc[1], 4), cc[2]],
            "geometry_center": [gc[0], round(-gc[1], 4), gc[2]],
            "size": list(r["size"]),
            "orientation": [round(float(v), 7) for v in ql],
            "frame_kind": r["frame_kind"],
            "vertex_count": r["vertex_count"],
            "estimated_planform_area_m2": r["estimated_planform_area_m2"],
            "estimated_mean_chord_m": r["estimated_mean_chord_m"],
        })
        comps.append(rec); by_name[name] = rec

    # order exactly like the coefficient table
    comps = [by_name[c["name"]] for c in coef]
    # symmetry check
    max_err = 0.0
    for c in comps:
        if c["name"].endswith("L"):
            r = by_name[c["name"][:-1] + "R"]
            max_err = max(max_err, abs(c["center"][1] + r["center"][1]),
                          abs(c["center"][0] - r["center"][0]), abs(c["center"][2] - r["center"][2]),
                          abs(c["size"][0] - r["size"][0]), abs(c["size"][2] - r["size"][2]))
    out = {
        "schema": "cosmfoundry.fa18d_aero_components",
        "schema_version": 2,
        "units": "metres",
        "frame": "+X up, +Y right span, +Z nose; origin at rest-pose bbox centre",
        "local_frame": "+X surface normal/up, +Y span, +Z chord (upstream); Orientation is local->part (FQuat x,y,z,w)",
        "center_definition": "lifting surfaces: area-weighted 25% chord line of real planform; bodies: real geometry OBB centre",
        "source": "FA18D_source.blend -> work/fa18d_detailed.npz/.json + fa18d_collision_hulls.json",
        "component_count": len(comps),
        "max_lr_mirror_error_m": max_err,
        "components": comps,
    }
    OUT.write_text(json.dumps(out, indent=1, ensure_ascii=False), encoding="utf-8")
    print("wrote", OUT, "components", len(comps), "L/R mirror error", max_err)
    for c in comps:
        print(f"{c['name']:16s} {c['kind']:12s} aeroC=({c['center'][0]:+.2f},{c['center'][1]:+.2f},{c['center'][2]:+.2f}) "
              f"geoSize=({c['size'][0]:.2f},{c['size'][1]:.2f},{c['size'][2]:.2f}) "
              f"q=({c['orientation'][0]:+.2f},{c['orientation'][1]:+.2f},{c['orientation'][2]:+.2f},{c['orientation'][3]:+.2f}) "
              f"estA={c['estimated_planform_area_m2']:.1f}/{c['area']:.1f}")


if __name__ == "__main__":
    main()
