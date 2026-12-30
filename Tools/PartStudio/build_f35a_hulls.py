"""Derive compact convex collision hulls for the F-35A from the detailed model
exported by export_f35a_mesh.py (F35A.blend, 729k tris).

Run:
  python Tools/PartStudio/build_f35a_hulls.py \
    --mesh Art/CF25R/f35a/work/f35a_detailed_mesh.npz \
    --meta Art/CF25R/f35a/work/f35a_detailed_mesh.json \
    --out  Art/CF25R/f35a/f35a_collision_hulls.json \
    --plot Art/CF25R/f35a/verification/f35a_collision_hulls.png

Segments the aircraft triangles into 15 airframe groups by source collection
and name (wings split inner/outer at |span| = 3.2 m), builds a convex hull per
group, then greedily keeps the vertices needed so every group vertex lies
inside the kept hull within EPS (10 mm).  Output vertices are part-frame metres
(+X up, +Y right, +Z nose, bbox centre at origin), identical to
FCosmPartPhysicsSpec / FCosmAirframeComponent coordinates.
"""
from __future__ import annotations

import argparse, json, math, os, sys
import numpy as np
from scipy.spatial import ConvexHull

EPS = 0.01   # max outside distance of any group vertex (m)
MAXV = 72    # max hull vertices per group
MIRROR_Y = np.array([1.0, -1.0, 1.0])
PAIRS = [("IntakeL", "IntakeR"), ("WingInnerL", "WingInnerR"), ("WingOuterL", "WingOuterR"),
         ("StabilatorL", "StabilatorR"), ("VerticalTailL", "VerticalTailR")]
PAIR_LEFT = {l for l, _ in PAIRS}
PAIR_RIGHT = {r for _, r in PAIRS}
PAIR_OF = {}
for l, r in PAIRS:
    PAIR_OF[l] = r
    PAIR_OF[r] = l


def load(mesh_path, meta_path):
    d = np.load(mesh_path)
    V = d["verts"].astype(np.float64)
    T = d["tris"].astype(np.int64)
    meta = json.load(open(meta_path))["objects"]
    return V, T, meta


def classify(src_objects, V, T):
    """Assign every triangle to one of the 15 airframe groups."""
    t0 = 0
    obj_of_tri = np.zeros(len(T), dtype=np.int32)
    for i, o in enumerate(src_objects):
        obj_of_tri[t0:t0 + o["ntris"]] = i
        t0 += o["ntris"]
    assert t0 == len(T)
    cent = V[T].mean(axis=1)
    names = [o["name"] for o in src_objects]
    cols = [o["collection"] for o in src_objects]
    groups = {}

    def group_of(i):
        nm, col = names[obj_of_tri[i]], cols[obj_of_tri[i]]
        x, y, z = cent[i]
        if col == "07b Airflow and engine":
            return None  # internal ducts
        if col == "07 • F135":
            return "Nozzle"
        if col == "05 • Wing":
            side = "L" if y < 0 else "R"
            return ("WingInner" if abs(y) <= 3.2 else "WingOuter") + side
        if col == "06 • Empennage":
            side = "L" if y < 0 else "R"
            if nm.startswith("tlH."):
                return "Stabilator" + side
            if nm.startswith("tlV."):
                return "VerticalTail" + side
            if nm.startswith("tlB."):
                return "FuselageAft"
            return None
        if col == "04 • Inlet and shoulders":
            side = "L" if y < 0 else "R"
            if z > 1.45:
                return "Intake" + side  # inlet + forward shoulder (LERX zone)
            return "FuselageCenter" if z > -2.25 else "FuselageAft"
        if col == "03 • Chin and ports":
            return "FuselageNose"
        if col == "01 • Airframe":
            if nm.startswith("Nose."):
                return "FuselageNose"
            if z > 4.45:
                return "FuselageNose"
            if z > 1.45:
                return "FuselageCockpit"
            if z > -2.25:
                return "FuselageCenter"
            return "FuselageAft"
        if col == "02 • Cockpit":
            return "FuselageCockpit"
        if col == "08 • Exterior fittings":
            if z > 4.45:
                return "FuselageNose"
            if z > 1.45:
                return "FuselageCockpit"
            return "FuselageCenter"
        return None

    for i in range(len(T)):
        g = group_of(i)
        if g is not None:
            groups.setdefault(g, []).append(i)
    return groups


def hull_volume_centroid(pts, hull):
    tris = hull.simplices
    a, b, c = pts[tris[:, 0]], pts[tris[:, 1]], pts[tris[:, 2]]
    r = pts[hull.vertices].mean(axis=0)
    vol6 = np.abs(np.einsum("ij,ij->i", a - r, np.cross(b - r, c - r)))
    vol = vol6.sum() / 6.0
    tet_c = (r + a + b + c) / 4.0
    cent = (tet_c * (vol6[:, None] / 6.0)).sum(axis=0) / vol
    area = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1).sum()
    return vol, cent, area


def pca_obb(pts):
    c = pts.mean(axis=0)
    w, vec = np.linalg.eigh(np.cov((pts - c).T))
    R = vec[:, np.argsort(w)[::-1]]
    if np.linalg.det(R) < 0:
        R[:, 2] *= -1
    lo, hi = ((pts - c) @ R).min(axis=0), ((pts - c) @ R).max(axis=0)
    return c, R, hi - lo


def greedy_cover_hull(pts, eps=EPS, maxv=MAXV, symmetric=False):
    """Start from 26-direction support points, add worst outside vertex until
    every point is inside within eps (or maxv vertices kept).

    With symmetric=True (point cloud already closed under y -> -y), kept
    vertices are closed under mirror as well and both mirrors are added
    together so the resulting hull is exactly y-symmetric."""
    dirs = []
    for sx in (-1, 0, 1):
        for sy in (-1, 0, 1):
            for sz in (-1, 0, 1):
                if sx == sy == sz == 0:
                    continue
                d = np.array([sx, sy, sz], float)
                dirs.append(d / np.linalg.norm(d))
    sel = {int(np.argmax(pts @ d)) for d in dirs}
    if symmetric:
        # map each vertex to its mirror index with a KD-tree
        from scipy.spatial import cKDTree
        tree = cKDTree(pts)
        _, idx = tree.query(pts * MIRROR_Y)
        mir = {i: int(idx[i]) for i in range(len(pts))}
        for i in list(sel):
            sel.add(mir[i])
    while True:
        sv = pts[sorted(sel)]
        if len(sv) < 4:
            sel |= {int(i) for i in ConvexHull(pts).vertices[:4]}
            continue
        sh = ConvexHull(sv)
        viol = pts @ sh.equations[:, :3].T + sh.equations[:, 3]
        mx = viol.max(axis=1)
        worst = int(np.argmax(mx))
        if mx[worst] <= eps or len(sel) >= maxv:
            return sorted(sel), float(mx.max()), sh
        sel.add(worst)
        if symmetric:
            sel.add(mir[worst])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mesh", default=r"Art/CF25R/f35a/work/f35a_detailed_mesh.npz")
    ap.add_argument("--meta", default=r"Art/CF25R/f35a/work/f35a_detailed_mesh.json")
    ap.add_argument("--out", default=r"Art/CF25R/f35a/f35a_collision_hulls.json")
    ap.add_argument("--plot", default="")
    args = ap.parse_args()

    V, T, src = load(args.mesh, args.meta)
    groups = classify(src, V, T)
    out = {
        "schema": "cosmfoundry.f35a_collision_hulls",
        "units": "metres",
        "frame": "+X up, +Y right, +Z nose; bbox centre at origin (same as SizeM / FCosmAirframeComponent)",
        "source": "Art/CF25R/f35a/F35A.blend via Tools/PartStudio/export_f35a_mesh.py",
        "hull_eps_m": EPS, "hull_max_vertices": MAXV,
        "hulls": [],
    }
    total_vol = 0.0
    sel_map = {}
    print(f"{'group':15s} {'pts':>6s} {'rawV':>5s} {'keepV':>5s} {'vol_m3':>7s} {'keepVol':>7s} {'area':>6s} {'maxOut':>7s} centroid / OBB dims")
    out["symmetry"] = ("L/R pairs share one mirrored hull; centreline hulls are built from "
                       "the y-mirrored point union and closed under y -> -y")
    # First pass: canonical clouds.  Pairs use the union of right-side points and
    # the mirrored left-side points (right-facing canonical cloud); centreline
    # groups use their own y-mirrored union.
    clouds = {}
    for g in sorted(groups):
        tis = np.array(groups[g])
        pts = V[np.unique(T[tis].reshape(-1))]
        if g in PAIR_LEFT:
            continue
        if g in PAIR_RIGHT:
            lp = g[:-1] + "L"
            lt = np.array(groups[lp])
            lpts = V[np.unique(T[lt].reshape(-1))]
            pts = np.vstack([pts, lpts * MIRROR_Y])
        else:
            pts = np.vstack([pts, pts * MIRROR_Y])
        clouds[g] = pts
    hull_data = {}
    for g in sorted(clouds):
        pts = clouds[g]
        symmetric = g not in PAIR_RIGHT
        raw = ConvexHull(pts)
        vol, c, area = hull_volume_centroid(pts, raw)
        sel_idx, max_out, sh = greedy_cover_hull(pts, symmetric=symmetric)
        sv = pts[sel_idx]
        svol, sc, _ = hull_volume_centroid(sv, sh)
        oc, oR, odims = pca_obb(pts)
        hull_data[g] = dict(pts=pts, raw=raw, vol=vol, c=c, area=area, sv=sv, svol=svol,
                            max_out=max_out, odims=odims, oR=oR)
        # store R under its name and mirrored copy under its L twin
        names = [(g, sv)] if g not in PAIR_RIGHT else [(g, sv), (PAIR_OF[g], sv * MIRROR_Y)]
        for nm, verts in names:
            hvol, hc, harea = hull_volume_centroid(verts, ConvexHull(verts))
            sel_map[nm] = verts
            total_vol += hvol
            d = hull_data[g]
            print(f"{nm:15s} {len(clouds[g]):6d} {len(d['raw'].vertices):5d} {len(verts):5d} {hvol:7.2f} "
                  f"{d['svol']:7.2f} {d['area']:6.1f} {d['max_out']:7.4f} "
                  f"({hc[0]:6.2f},{hc[1]:6.2f},{hc[2]:6.2f}) {d['odims'][0]:.2f}x{d['odims'][1]:.2f}x{d['odims'][2]:.2f}")
            out["hulls"].append({
                "name": nm, "triangles": int(len(groups[nm])), "unique_points": int(len(clouds[g])),
                "hull_vertices_raw": int(len(d["raw"].vertices)),
                "vertices": verts.round(4).tolist(),
                "max_outside_m": round(float(d["max_out"]), 5),
                "volume_m3": round(float(hvol), 4), "hull_volume_m3": round(float(hvol), 4),
                "area_m2": round(float(d["area"]), 3), "centroid": hc.round(4).tolist(),
                "obb_center": oc.round(4).tolist() if False else d["c"].round(4).tolist(),
                "obb_axes": d["oR"].round(5).tolist(),
                "obb_extent_m": d["odims"].round(4).tolist(),
            })
    # symmetry assertions
    by = {h["name"]: np.array(h["vertices"]) for h in out["hulls"]}
    max_sym_err = 0.0
    for l, r in PAIRS:
        vl, vr = by[l], by[r]
        # match each L vertex to nearest mirrored R vertex
        m = vr * MIRROR_Y
        for p in vl:
            max_sym_err = max(max_sym_err, float(np.min(np.linalg.norm(m - p, axis=1))))
    for g in ("FuselageNose", "FuselageCockpit", "FuselageCenter", "FuselageAft", "Nozzle"):
        v = by[g]; m = v * MIRROR_Y
        for p in v:
            max_sym_err = max(max_sym_err, float(np.min(np.linalg.norm(m - p, axis=1))))
    print(f"symmetry check: max mirror vertex error = {max_sym_err:.6f} m")
    out["symmetry_max_error_m"] = round(max_sym_err, 6)

    inside = np.zeros(len(V), dtype=bool)
    minv = np.full(len(V), 1e9)
    for g, sv in sel_map.items():
        sh = ConvexHull(sv)
        mx = (V @ sh.equations[:, :3].T + sh.equations[:, 3]).max(axis=1)
        inside |= (mx <= EPS + 1e-4)
        minv = np.minimum(minv, mx)
    out["coverage"] = {"inside_fraction": float(inside.mean()), "max_outside_m": float(minv.max()),
                       "p99_outside_m": float(np.percentile(minv, 99))}
    out["total_hull_volume_m3"] = round(total_vol, 2)
    out["single_box_volume_m3"] = round(3.323 * 10.722 * 15.67, 2)
    out["total_hull_vertices"] = int(sum(len(v) for v in sel_map.values()))
    print(f"sum hull volume {total_vol:.1f} m3 vs single box 558.1 m3 ({100*total_vol/558.1:.1f}%); "
          f"vertices kept {out['total_hull_vertices']}; coverage {100*inside.mean():.2f}% "
          f"(max outside {minv.max():.4f} m)")

    # current 17-box reference table (from CosmVesselPartCatalog.cpp via model_ref.py)
    try:
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "AeroCfd", "f35a_su2", "scripts"))
        import model_ref as mr
        box_by_name = {c.name: c for c in mr.f35_components()}
        out["vs_boxes"] = []
        for g in sorted(groups):
            h = [x for x in out["hulls"] if x["name"] == g][0]
            b = box_by_name.get(g)
            if b:
                out["vs_boxes"].append({
                    "hull": g, "hull_centroid": h["centroid"], "box_center": list(b.center),
                    "box_size": list(b.size),
                    "delta_center": (np.array(h["centroid"]) - np.array(b.center)).round(3).tolist()})
    except Exception as e:
        print("box reference skipped:", e)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    json.dump(out, open(args.out, "w"), indent=1)
    print("wrote", args.out)

    if args.plot:
        render_plot(args.plot, V, out)


def render_plot(path, V, out):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from scipy.spatial import ConvexHull
    rng = np.random.default_rng(1)
    Vs = V[rng.choice(len(V), size=min(25000, len(V)), replace=False)]
    colors = plt.cm.tab20(np.linspace(0, 1, len(out["hulls"])))
    fig, axes = plt.subplots(1, 3, figsize=(16, 5.2))
    views = [(1, 2, "Top: span Y / nose Z"), (2, 0, "Side: nose Z / up X"), (1, 0, "Front: span Y / up X")]
    for ax, (a, b, title) in zip(axes, views):
        ax.scatter(Vs[:, a], Vs[:, b], s=0.15, c="#bbbbbb", alpha=0.5, linewidths=0)
        for col, h in zip(colors, out["hulls"]):
            sv = np.array(h["vertices"])
            hull = ConvexHull(sv)
            edges = set()
            for tri in hull.simplices:
                for i in range(3):
                    edges.add(tuple(sorted((int(tri[i]), int(tri[(i + 1) % 3])))))
            for i, j in edges:
                ax.plot([sv[i, a], sv[j, a]], [sv[i, b], sv[j, b]], "-", color=col, lw=0.55, alpha=0.85)
            c = np.array(h["centroid"])
            ax.text(c[a], c[b], h["name"], fontsize=5.5, ha="center", va="center")
        ax.set_title(title, fontsize=9); ax.set_aspect("equal"); ax.grid(True, alpha=0.2, lw=0.3)
    fig.suptitle("F-35A detailed mesh (gray) + 15 convex collision hulls (prototype)", fontsize=10)
    fig.tight_layout()
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    fig.savefig(path, dpi=150)
    print("wrote", path)


if __name__ == "__main__":
    main()
