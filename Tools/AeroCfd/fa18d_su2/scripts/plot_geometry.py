"""Plot F/A-18D geometry consistency: source, 21 collision hulls, 38 aero boxes, rigid body.

Outputs (Docs/Verification by default):
  FA18D_GEOMETRY_STACK.png     3x3 top/side/front stack of source+hulls, aero boxes, overlay
  FA18D_GEOMETRY_3D.png        three 3D views (hulls, aero boxes, overlay + anchors)
  FA18D_MODEL_CONSISTENCY.png  quantitative consistency audit
  Tools/AeroCfd/fa18d_su2/results/geometry_consistency.json
"""
from __future__ import annotations

import json
import os
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.lines import Line2D
from matplotlib.patches import Patch, Polygon, Rectangle
from mpl_toolkits.mplot3d.art3d import Poly3DCollection
import numpy as np
from scipy.spatial import ConvexHull

HERE = Path(__file__).resolve().parent
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(HERE))
import geom
import model_ref as mr

OUT = Path(os.environ.get("FA18D_GEOM_DIR", ROOT / "Docs/Verification"))
OUT.mkdir(parents=True, exist_ok=True)
RES = ROOT / "Tools/AeroCfd/fa18d_su2/results"
RES.mkdir(parents=True, exist_ok=True)

KIND_COLORS = {
    "Fuselage": "#64748b", "Intake": "#0ea5e9", "LERX": "#8b5cf6", "Wing": "#2563eb",
    "Flap": "#38bdf8", "Aileron": "#06b6d4", "Slat": "#14b8a6", "Stabilator": "#f97316",
    "VerticalTail": "#eab308", "Rudder": "#d97706", "Nozzle": "#ef4444",
    "SpeedBrake": "#ec4899", "Other": "#94a3b8",
}
HULL_COLORS = {
    "FuselageNose": "#475569", "FuselageCockpit": "#64748b", "FuselageCenter": "#94a3b8",
    "FuselageAft": "#334155", "IntakeL": "#0ea5e9", "IntakeR": "#0ea5e9",
    "LEXL": "#8b5cf6", "LEXR": "#8b5cf6", "WingInnerL": "#2563eb", "WingInnerR": "#2563eb",
    "WingOuterL": "#60a5fa", "WingOuterR": "#60a5fa", "StabilatorL": "#f97316",
    "StabilatorR": "#f97316", "VerticalTailL": "#eab308", "VerticalTailR": "#eab308",
    "NozzleL": "#ef4444", "NozzleR": "#ef4444", "GearNose": "#22c55e",
    "GearL": "#16a34a", "GearR": "#16a34a",
}

CATALOG_ENVELOPE = np.array([4.660, 11.430, 17.067])
CG = mr.CG
GEAR_POINTS = np.array([[-2.324, 0.174, 2.983], [-2.324, -0.174, 2.983],
                        [-2.324, 1.555, -3.067], [-2.324, -1.555, -3.067]])
NOZZLE_PIVOT = np.array([-0.416, 0.0, -7.256])
WING_AC = np.array([-0.35, 0.0, -1.794])
WET_MASS = 15380.0
DRY_MASS = 10455.0
INERTIA_DRY = np.array([211500.0, 127800.0, 28500.0])
INERTIA_WET = INERTIA_DRY * WET_MASS / DRY_MASS


def load_hulls():
    j = json.loads((ROOT / "Art/CF25R/fa18d/fa18d_collision_hulls.json").read_text(encoding="utf-8"))
    out = []
    for h in j["hulls"]:
        V = np.asarray(h["vertices"], dtype=float)
        ch = ConvexHull(V)
        lo, hi = V.min(0), V.max(0)
        out.append(dict(name=h["name"], V=V, hull=ch, lo=lo, hi=hi, center=(lo + hi) * 0.5,
                        size=hi - lo, volume=h["volume_m3"], triangles=h["triangles"],
                        max_outside=h["max_outside_m"]))
    return j, out


def source_points_part_frame(limit=40000):
    z = np.load(ROOT / "Art/CF25R/fa18d/work/fa18d_detailed.npz")
    V = z["verts"].astype(np.float64)
    cen = np.array([-2.384185791015625e-07, -0.0017237663269042969, 2.330001351005348])
    # art (x right, y aft, z up) -> part (X=up, Y=right, Z=nose)
    P = np.column_stack([V[:, 2] - cen[2], V[:, 0] - cen[0], -(V[:, 1] - cen[1])])
    rng = np.random.default_rng(180)
    if len(P) > limit:
        idx = rng.choice(len(P), size=limit, replace=False)
        P = P[idx]
    return P


def points_in_hull(P, eqtol=1e-9):
    """Boolean mask of points inside at least one convex hull."""
    inside = np.zeros(len(P), dtype=bool)
    P_h = np.column_stack([P, np.ones(len(P))])
    for h in HULLS:
        eq = h["hull"].equations
        inside |= np.all(P_h @ eq.T <= eqtol, axis=1)
    return inside


def box_grid(comp, n=12):
    t = (np.arange(n) + 0.5) / n - 0.5
    X, Y, Z = np.meshgrid(t * comp.size[0], t * comp.size[1], t * comp.size[2], indexing="ij")
    local = np.column_stack([X.ravel(), Y.ravel(), Z.ravel()])
    R = mr.quat_rot_matrix(comp.quat)
    return local @ R.T + np.asarray(comp.center, float)


def compute_consistency(hulls_json, hulls):
    comps = mr.fa18_components()
    rows = []
    for c in comps:
        P = box_grid(c)
        frac = float(points_in_hull(P).mean())
        group = "external" if c.name in mr.EXTERNAL_MOLD_LINE else ("pylon" if c.name in mr.PYLONS else "virtual")
        rows.append({
            "name": c.name, "kind": c.kind, "group": group, "inside_hull_frac": round(frac, 4),
            "center": list(c.center), "size": list(c.size),
            "area_m2": c.area, "side_area_m2": c.side, "drag_area_m2": c.drag,
            "wave_area_m2": c.wave, "vortex_lift": c.vortex, "control_eff": c.control,
            "fold": c.fold, "gear": c.gear, "hook": c.hook,
        })
    by_name = {r["name"]: r for r in rows}
    matched = []
    hmap = {h["name"]: h for h in hulls}
    for c in comps:
        if c.name not in hmap:
            continue
        h = hmap[c.name]
        ac = np.asarray(c.center, float)
        asz = np.asarray(c.size, float)
        matched.append({
            "name": c.name, "kind": c.kind,
            "aero_center": ac.tolist(), "aero_size": asz.tolist(),
            "hull_center": h["center"].tolist(), "hull_size": h["size"].tolist(),
            "delta_center": (ac - h["center"]).tolist(), "delta_size": (asz - h["size"]).tolist(),
            "inside_hull_frac": by_name[c.name]["inside_hull_frac"],
        })

    all_pts = np.vstack([c.corners() for c in comps])
    ext_comps = [c for c in comps if c.name in mr.EXTERNAL_MOLD_LINE]
    ext_pts = np.vstack([c.corners() for c in ext_comps])
    hull_pts = np.vstack([h["V"] for h in hulls])
    envelope = {
        "source_mesh": (source_points_all_bbox()).tolist(),
        "catalog_SizeM": CATALOG_ENVELOPE.tolist(),
        "hulls_union": (hull_pts.max(0) - hull_pts.min(0)).tolist(),
        "aero_all_38": (all_pts.max(0) - all_pts.min(0)).tolist(),
        "aero_external_28": (ext_pts.max(0) - ext_pts.min(0)).tolist(),
    }
    budgets = {
        "lift_area_total": sum(c.area for c in comps if c.kind in mr.LIFTING_KINDS),
        "fixed_wing_area": sum(c.area for c in comps if c.kind == "Wing"),
        "flap_area": sum(c.area for c in comps if c.kind == "Flap"),
        "aileron_area": sum(c.area for c in comps if c.kind == "Aileron"),
        "slat_area": sum(c.area for c in comps if c.kind == "Slat"),
        "stabilator_area": sum(c.area for c in comps if c.kind == "Stabilator"),
        "fin_rudder_area": sum(c.area for c in comps if c.kind in ("VerticalTail", "Rudder")),
        "lex_area": sum(c.area for c in comps if c.kind == "LERX"),
        "side_area_total": sum(c.side for c in comps),
        "drag_area_clean": sum(c.drag_total_clean for c in comps),
        "wave_area_total": sum(c.wave for c in comps),
        "speed_brake_area": sum(c.area for c in comps if c.kind == "SpeedBrake"),
    }
    rigid = {
        "dry_mass_kg": DRY_MASS, "fuel_kg": 4925.0, "wet_mass_kg": WET_MASS,
        "com_m": CG.tolist(), "wing_ac_m": WING_AC.tolist(), "wing_ac_offset_m": float(CG[2] - WING_AC[2]),
        "inertia_dry_kgm2": INERTIA_DRY.tolist(), "inertia_wet_kgm2": INERTIA_WET.round(1).tolist(),
        "nozzle_pivot_m": NOZZLE_PIVOT.tolist(),
        "gear_contacts_m": GEAR_POINTS.tolist(), "wheel_track_m": 3.11, "wheelbase_m": 6.05,
    }
    summary = {
        "schema": "cosmfoundry.fa18d_geometry_consistency", "schema_version": 1,
        "frame": "+X up, +Y right span, +Z nose; metres; origin at rest-pose bbox centre",
        "hull_count": len(hulls), "hull_volume_m3": hulls_json["total_hull_volume_m3"],
        "single_box_volume_m3": hulls_json["single_box_volume_m3"],
        "coverage": hulls_json["coverage"], "symmetry_max_error_m": hulls_json["symmetry_max_error_m"],
        "component_counts": {"all": len(comps), "external_airframe": len(ext_comps),
                             "pylons": len(mr.PYLONS), "virtual_drag": len(mr.VIRTUAL_DRAG_ITEMS)},
        "mean_box_inside_hull_frac": {
            "all_38": round(float(np.mean([r["inside_hull_frac"] for r in rows])), 4),
            "external_28": round(float(np.mean([r["inside_hull_frac"] for r in rows
                                                if r["group"] == "external"])), 4),
            "pylons_7": round(float(np.mean([r["inside_hull_frac"] for r in rows
                                             if r["group"] == "pylon"])), 4),
            "virtual_3": round(float(np.mean([r["inside_hull_frac"] for r in rows
                                              if r["group"] == "virtual"])), 4),
        },
        "envelope_m": envelope, "budgets": budgets, "rigid_body": rigid,
        "components": rows, "matched_pairs": matched,
    }
    return summary


def source_points_all_bbox():
    z = np.load(ROOT / "Art/CF25R/fa18d/work/fa18d_detailed.npz")
    V = z["verts"].astype(np.float64)
    cen = np.array([-2.384185791015625e-07, -0.0017237663269042969, 2.330001351005348])
    P = np.column_stack([V[:, 2] - cen[2], V[:, 0] - cen[0], -(V[:, 1] - cen[1])])
    return P.max(0) - P.min(0)


def project_pts(P, view):
    if view == "top":       # looking down -X: screen x = +Y (right wing right), screen y = +Z (nose up)
        return np.column_stack([P[:, 1], P[:, 2]])
    if view == "side":      # looking from +Y: screen x = +Z (nose right), screen y = +X (up)
        return np.column_stack([P[:, 2], P[:, 0]])
    if view == "front":     # looking from +Z (nose): screen x = -Y (viewer-left = aircraft right), y = +X
        return np.column_stack([-P[:, 1], P[:, 0]])
    raise ValueError(view)


def hull_proj_polygon(h, view):
    P2 = project_pts(h["V"], view)
    ch = ConvexHull(P2)
    return P2[ch.vertices]


def box_proj_rect(comp, view):
    P = comp.corners()
    P2 = project_pts(P, view)
    lo, hi = P2.min(0), P2.max(0)
    return lo, hi


VIEW_LABELS = {
    "top": ("Y right span (m)", "Z nose (m)", "Top (look down -X)"),
    "side": ("Z nose (m)", "X up (m)", "Side (from +Y)"),
    "front": ("-Y right span (m)", "X up (m)", "Front (from +Z nose)"),
}
LIMITS = {
    "top": ((-6.2, 6.2), (-9.15, 9.15)),
    "side": ((-9.15, 9.15), (-3.35, 3.35)),
    "front": ((-6.2, 6.2), (-3.35, 3.35)),
}


def style_2d(ax, view):
    xl, yl = LIMITS[view]
    ax.set_xlim(*xl); ax.set_ylim(*yl); ax.set_aspect("equal")
    ax.set_xlabel(VIEW_LABELS[view][0], fontsize=8)
    ax.set_ylabel(VIEW_LABELS[view][1], fontsize=8)
    ax.grid(True, alpha=0.18, lw=0.5)
    ax.tick_params(labelsize=7)


def fig_stack(source_pts, comps, hulls, summary):
    fig, axes = plt.subplots(3, 3, figsize=(15.5, 16.5))
    # subsample source for display
    rng = np.random.default_rng(7)
    disp = source_pts[rng.choice(len(source_pts), size=min(45000, len(source_pts)), replace=False)]
    for col, view in enumerate(("top", "side", "front")):
        # row 0: source + hull silhouettes
        ax = axes[0, col]
        S2 = project_pts(disp, view)
        ax.scatter(S2[:, 0], S2[:, 1], s=0.12, c="#9ca3af", alpha=0.35, linewidths=0, rasterized=True)
        for h in hulls:
            poly = hull_proj_polygon(h, view)
            c = HULL_COLORS.get(h["name"], "#64748b")
            ax.add_patch(Polygon(poly, closed=True, facecolor=c, edgecolor=c, alpha=0.13, lw=0))
            ax.plot(np.r_[poly[:, 0], poly[0, 0]], np.r_[poly[:, 1], poly[0, 1]], color=c, lw=0.9, alpha=0.9)
        style_2d(ax, view)
        if col == 0:
            ax.set_ylabel("X up (m) · " + ("" if view == "top" else ""), fontsize=8)
        ax.set_title(("Source mesh + 21 convex collision hulls" if col == 0 else "") +
                     ("\n" + VIEW_LABELS[view][2] if col == 0 else VIEW_LABELS[view][2]), fontsize=9.5)
        if col == 0:
            ax.text(0.02, 0.02, f"source 1.97M tris\nhulls: {summary['hull_count']} · "
                    f"{summary['hull_volume_m3']:.1f} m³\ncoverage {100*summary['coverage']['inside_fraction']:.2f}%",
                    transform=ax.transAxes, fontsize=7.5, va="bottom",
                    bbox=dict(fc="white", ec="#cbd5e1", alpha=0.88, pad=3))

        # row 1: aero component boxes
        ax = axes[1, col]
        for c in comps:
            lo, hi = box_proj_rect(c, view)
            colr = KIND_COLORS.get(c.kind, "#94a3b8")
            if c.name in mr.PYLONS or c.name in mr.VIRTUAL_DRAG_ITEMS:
                ax.add_patch(Rectangle((lo[0], lo[1]), hi[0] - lo[0], hi[1] - lo[1],
                                       facecolor="none", edgecolor=colr, lw=0.9, ls="--", alpha=0.95))
            else:
                ax.add_patch(Rectangle((lo[0], lo[1]), hi[0] - lo[0], hi[1] - lo[1],
                                       facecolor=colr, edgecolor=colr, alpha=0.22, lw=0.0))
                ax.add_patch(Rectangle((lo[0], lo[1]), hi[0] - lo[0], hi[1] - lo[1],
                                       facecolor="none", edgecolor=colr, lw=0.85, alpha=0.95))
        for (x, y, txt, ha) in AERO_LABELS_TOP:
            if view == "top":
                ax.annotate(txt, (x, y), fontsize=6.6, ha=ha, va="center", color="#111827",
                            bbox=dict(fc="white", ec="none", alpha=0.70, pad=0.5))
        style_2d(ax, view)
        ax.set_title(("38 aero boxes: 28 airframe solid · 7 pylon + 3 virtual dashed"
                      if col == 0 else "") + ("\n" + VIEW_LABELS[view][2] if col == 0 else VIEW_LABELS[view][2]),
                     fontsize=9.0)

        # row 2: overlay + anchors
        ax = axes[2, col]
        ax.scatter(S2[:, 0], S2[:, 1], s=0.10, c="#cbd5e1", alpha=0.55, linewidths=0, rasterized=True)
        for h in hulls:
            poly = hull_proj_polygon(h, view)
            ax.plot(np.r_[poly[:, 0], poly[0, 0]], np.r_[poly[:, 1], poly[0, 1]], color="#1d4ed8", lw=1.15, alpha=0.8)
        for c in comps:
            lo, hi = box_proj_rect(c, view)
            if c.name in mr.PYLONS or c.name in mr.VIRTUAL_DRAG_ITEMS:
                ax.add_patch(Rectangle((lo[0], lo[1]), hi[0] - lo[0], hi[1] - lo[1],
                                       facecolor="none", edgecolor="#f97316", lw=0.9, ls="--", alpha=0.95))
            else:
                ax.add_patch(Rectangle((lo[0], lo[1]), hi[0] - lo[0], hi[1] - lo[1],
                                       facecolor="none", edgecolor="#dc2626", lw=0.9, alpha=0.9))
        # anchors
        P_anchor = project_pts(np.vstack([CG, WING_AC, NOZZLE_PIVOT, GEAR_POINTS]), view)
        ax.scatter(P_anchor[0, 0], P_anchor[0, 1], marker="*", s=150, c="#16a34a", edgecolors="k", lw=0.5,
                   zorder=8, label="CG (-0.35, 0, -1.83)")
        ax.scatter(P_anchor[1, 0], P_anchor[1, 1], marker="P", s=55, c="#7c3aed", edgecolors="k", lw=0.4,
                   zorder=8, label="Wing AC z=-1.794")
        ax.scatter(P_anchor[2, 0], P_anchor[2, 1], marker="X", s=60, c="#db2777", edgecolors="k", lw=0.4,
                   zorder=8, label="Nozzle pivot")
        ax.scatter(P_anchor[3:, 0], P_anchor[3:, 1], marker="v", s=45, c="#f59e0b", edgecolors="k", lw=0.4,
                   zorder=8, label="4 wheel contacts")
        style_2d(ax, view)
        ax.set_title(("Overlay + rigid-body anchors" if col == 0 else "") +
                     ("\n" + VIEW_LABELS[view][2] if col == 0 else VIEW_LABELS[view][2]), fontsize=9.5)
        if col == 0:
            ax.legend(loc="lower left", fontsize=6.4, framealpha=0.9, ncol=2)

    # kind legend
    kind_order = ["Fuselage", "Intake", "LERX", "Wing", "Flap", "Aileron", "Slat", "Stabilator",
                  "VerticalTail", "Rudder", "Nozzle", "SpeedBrake", "Other"]
    handles = [Patch(facecolor=KIND_COLORS[k], edgecolor=KIND_COLORS[k], label=k) for k in kind_order]
    handles += [Line2D([0], [0], color="#1d4ed8", lw=1.4, label="Collision hull outline"),
                Line2D([0], [0], color="#dc2626", lw=1.2, label="Aero box (solid)"),
                Line2D([0], [0], color="#f97316", lw=1.2, ls="--", label="Aero box (pylon/virtual)")]
    fig.legend(handles=handles, loc="lower center", ncol=8, fontsize=8, frameon=False, bbox_to_anchor=(0.5, 0.012))
    fig.suptitle("F/A-18D geometry stack: source mesh ⟷ 21 convex collision hulls ⟷ 38 aero component boxes",
                 fontsize=14, y=0.995)
    fig.tight_layout(rect=(0, 0.055, 1, 0.985), h_pad=1.1, w_pad=0.8)
    p = OUT / "FA18D_GEOMETRY_STACK.png"
    fig.savefig(p, dpi=150)
    plt.close(fig)
    print("wrote", p)


# Short labels drawn on the top view of the aero-box row; coordinates are (Y, Z).
AERO_LABELS_TOP = [
    (1.55, 7.0, "FuselageNose", "left"), (2.35, 4.35, "Cockpit", "left"),
    (2.1, 1.55, "IntakeR", "left"), (1.55, -0.5, "Center", "left"),
    (2.1, -4.35, "Aft", "left"), (1.45, -7.15, "NozzleR", "left"),
    (1.35, 2.55, "LEXR", "left"), (3.7, 0.55, "WingInnerR", "center"),
    (4.9, -2.45, "WingOuterR", "center"), (2.65, -3.55, "FlapR", "center"),
    (4.6, -3.75, "AileronR", "center"), (2.65, -2.4, "SlatR", "center"),
    (2.35, -6.65, "StabilatorR", "center"), (1.45, -4.95, "VerticalTailR", "center"),
    (0.55, -3.6, "SpeedBrake", "right"), (0.0, 1.4, "PylonCenter", "right"),
    (2.0, -1.2, "Gear (virtual)", "right"),
]


def hull_3d_collection(ax, hulls, alpha=0.32, edge_alpha=0.35, only_faces=True):
    for h in hulls:
        V = h["V"]
        tris = V[h["hull"].simplices]
        c = HULL_COLORS.get(h["name"], "#64748b")
        pc = Poly3DCollection(tris, facecolors=c, edgecolors=c, linewidths=0.15, alpha=alpha)
        ax.add_collection3d(pc)


def box_3d_faces(comp):
    c = np.asarray(comp.center, float); h = np.asarray(comp.size, float) * 0.5
    # 8 corners indexed by bits x,y,z
    P = np.array([[c[0] + (1 if i & 1 else -1) * h[0],
                   c[1] + (1 if i & 2 else -1) * h[1],
                   c[2] + (1 if i & 4 else -1) * h[2]] for i in range(8)])
    faces_idx = [(0, 1, 3, 2), (4, 5, 7, 6), (0, 1, 5, 4), (2, 3, 7, 6), (0, 2, 6, 4), (1, 3, 7, 5)]
    # convert (X,Y,Z) -> plot (Y,Z,X)
    P3 = np.column_stack([P[:, 1], P[:, 2], P[:, 0]])
    return P3, faces_idx


def setup_3d(ax, title):
    ax.set_xlim(-6.2, 6.2); ax.set_ylim(-9.2, 9.2); ax.set_zlim(-3.4, 3.4)
    ax.set_box_aspect((12.4, 18.4, 6.8), zoom=1.22)
    ax.set_xlabel("Y right span (m)", fontsize=8, labelpad=4)
    ax.set_ylabel("Z nose (m)", fontsize=8, labelpad=4)
    ax.set_zlabel("X up (m)", fontsize=8, labelpad=2)
    ax.tick_params(labelsize=6.5, pad=1)
    ax.view_init(elev=20, azim=48)
    ax.set_title(title, fontsize=10.5, pad=6)


def fig_3d(source_pts, comps, hulls, summary):
    fig = plt.figure(figsize=(17, 6.2))
    rng = np.random.default_rng(3)
    sub = source_pts[rng.choice(len(source_pts), size=6000, replace=False)]

    # (a) hulls + source
    ax = fig.add_subplot(1, 3, 1, projection="3d")
    P3 = np.column_stack([sub[:, 1], sub[:, 2], sub[:, 0]])
    ax.scatter(P3[:, 0], P3[:, 1], P3[:, 2], s=0.5, c="#cbd5e1", alpha=0.25, depthshade=False)
    hull_3d_collection(ax, hulls, alpha=0.34)
    g = CG; ax.scatter([g[1]], [g[2]], [g[0]], marker="*", s=110, c="#16a34a", edgecolors="k", lw=0.5, depthshade=False)
    setup_3d(ax, f"(a) 21 convex collision hulls · {summary['hull_volume_m3']:.1f} m³")
    # (b) aero boxes
    ax = fig.add_subplot(1, 3, 2, projection="3d")
    for c in comps:
        P3, faces = box_3d_faces(c)
        colr = KIND_COLORS.get(c.kind, "#94a3b8")
        tris = [P3[list(f)] for f in faces]
        if c.name in mr.PYLONS or c.name in mr.VIRTUAL_DRAG_ITEMS:
            pc = Poly3DCollection(tris, facecolors="none", edgecolors=colr, linewidths=0.7, linestyles="--", alpha=0.9)
        else:
            pc = Poly3DCollection(tris, facecolors=colr, edgecolors=colr, linewidths=0.35, alpha=0.22)
        ax.add_collection3d(pc)
    g = CG; ax.scatter([g[1]], [g[2]], [g[0]], marker="*", s=110, c="#16a34a", edgecolors="k", lw=0.5, depthshade=False)
    setup_3d(ax, "(b) 38 aero component boxes (colored by kind)")
    # (c) overlay
    ax = fig.add_subplot(1, 3, 3, projection="3d")
    hull_3d_collection(ax, hulls, alpha=0.10)
    for c in comps:
        P3, faces = box_3d_faces(c)
        colr = KIND_COLORS.get(c.kind, "#94a3b8")
        for f in faces:
            idx = list(f) + [f[0]]
            ax.plot(P3[idx, 0], P3[idx, 1], P3[idx, 2], color=colr, lw=0.55, alpha=0.85,
                    ls="--" if (c.name in mr.PYLONS or c.name in mr.VIRTUAL_DRAG_ITEMS) else "-")
    for p, mk, col, lab in [(CG, "*", "#16a34a", "CG"), (WING_AC, "P", "#7c3aed", "Wing AC"),
                            (NOZZLE_PIVOT, "X", "#db2777", "Nozzle pivot")]:
        ax.scatter([p[1]], [p[2]], [p[0]], marker=mk, s=90 if mk == "*" else 45, c=col,
                   edgecolors="k", lw=0.4, depthshade=False)
    for p in GEAR_POINTS:
        ax.scatter([p[1]], [p[2]], [p[0]], marker="v", s=35, c="#f59e0b", edgecolors="k", lw=0.4, depthshade=False)
    setup_3d(ax, "(c) Overlay: hulls + aero boxes + rigid-body anchors")

    handles = [Patch(facecolor=KIND_COLORS[k], edgecolor=KIND_COLORS[k], label=k)
               for k in ("Fuselage", "Intake", "LERX", "Wing", "Flap", "Aileron", "Slat",
                         "Stabilator", "VerticalTail", "Rudder", "Nozzle", "SpeedBrake", "Other")]
    fig.legend(handles=handles, loc="lower center", ncol=13, fontsize=7.5, frameon=False, bbox_to_anchor=(0.5, 0.0))
    fig.suptitle("F/A-18D 3D geometry stack (axes: Y right span, Z nose, X up)", fontsize=13, y=0.99)
    fig.tight_layout(rect=(0, 0.055, 1, 0.96))
    p = OUT / "FA18D_GEOMETRY_3D.png"
    fig.savefig(p, dpi=150)
    plt.close(fig)
    print("wrote", p)


def fig_consistency(summary):
    comps_rows = summary["components"]
    matched = summary["matched_pairs"]
    fig = plt.figure(figsize=(18.0, 10.6))
    gs = fig.add_gridspec(2, 3, hspace=0.38, wspace=0.28)

    # (a) box sample points inside any collision hull, ordered by group/kind
    ax = fig.add_subplot(gs[0, 0])
    order = {"external": 0, "pylon": 1, "virtual": 2}
    rows = sorted(comps_rows, key=lambda r: (order[r["group"]], -r["inside_hull_frac"]))
    names = [r["name"] for r in rows]
    vals = [100.0 * r["inside_hull_frac"] for r in rows]
    cols = ["#dc2626" if r["group"] == "external" else ("#f59e0b" if r["group"] == "pylon" else "#64748b") for r in rows]
    y = np.arange(len(rows))
    ax.barh(y, vals, color=cols, alpha=0.9)
    ax.set_yticks(y); ax.set_yticklabels(names, fontsize=6.0)
    ax.invert_yaxis()
    ax.axvline(100 * summary["mean_box_inside_hull_frac"]["external_28"], color="#7f1d1d", ls="--", lw=1,
               label=f"external mean {100*summary['mean_box_inside_hull_frac']['external_28']:.1f}%")
    ax.axvline(100 * summary["mean_box_inside_hull_frac"]["all_38"], color="k", ls=":", lw=1,
               label=f"all-38 mean {100*summary['mean_box_inside_hull_frac']['all_38']:.1f}%")
    ax.set_xlim(0, 105); ax.set_xlabel("aero box volume sample inside 21 hulls (%)", fontsize=8)
    ax.set_title("(a) Aero box ↔ collision hull overlap by component", fontsize=10)
    grp_handles = [Patch(facecolor="#dc2626", label="airframe 28"), Patch(facecolor="#f59e0b", label="pylon 7"),
                   Patch(facecolor="#64748b", label="virtual 3")]
    h0, l0 = ax.get_legend_handles_labels()
    ax.legend(h0 + grp_handles, l0 + [p.get_label() for p in grp_handles], fontsize=6.2,
              loc="lower right", ncol=2, framealpha=0.92)
    ax.grid(True, axis="x", alpha=0.25); ax.tick_params(axis="x", labelsize=7)

    # (b) matched 18 pairs: center offset and size difference
    ax = fig.add_subplot(gs[0, 1])
    x = np.arange(len(matched)); w = 0.26
    dc = np.array([m["delta_center"] for m in matched])
    ds = np.array([m["delta_size"] for m in matched])
    ax.bar(x - w, dc[:, 2], w, label="Δcenter Z (nose)", color="#2563eb")
    ax.bar(x, dc[:, 0], w, label="Δcenter X (up)", color="#f97316")
    ax.bar(x + w, dc[:, 1], w, label="Δcenter Y (span)", color="#16a34a")
    ax.axhline(0, color="k", lw=0.6)
    ax.set_xticks(x); ax.set_xticklabels([m["name"].replace("Fuselage", "Fus.") for m in matched],
                                         rotation=60, ha="right", fontsize=6.4)
    ax.set_ylabel("aero box − hull bbox center (m)", fontsize=8)
    ax.set_title("(b) Direct-name pairs (18): aero box center offset vs hull bbox", fontsize=10)
    ax.grid(True, axis="y", alpha=0.25); ax.legend(fontsize=6.4, ncol=3); ax.tick_params(axis="y", labelsize=7)

    # (c) matched 18 pairs: size difference
    ax = fig.add_subplot(gs[0, 2])
    ax.bar(x - w, ds[:, 2], w, label="Δsize Z (chord)", color="#2563eb")
    ax.bar(x, ds[:, 0], w, label="Δsize X (height)", color="#f97316")
    ax.bar(x + w, ds[:, 1], w, label="Δsize Y (span)", color="#16a34a")
    ax.axhline(0, color="k", lw=0.6)
    ax.set_xticks(x); ax.set_xticklabels([m["name"].replace("Fuselage", "Fus.") for m in matched],
                                         rotation=60, ha="right", fontsize=6.4)
    ax.set_ylabel("aero box − hull bbox size (m)", fontsize=8)
    ax.set_title("(c) Direct-name pairs (18): size difference", fontsize=10)
    ax.grid(True, axis="y", alpha=0.25); ax.legend(fontsize=6.4, ncol=3); ax.tick_params(axis="y", labelsize=7)

    # (d) envelope comparison
    ax = fig.add_subplot(gs[1, 0])
    env = summary["envelope_m"]
    labels = ["source mesh\n1.97M tris", "catalog\nSizeM", "21-hull union", "aero all 38", "aero external 28"]
    keys = ["source_mesh", "catalog_SizeM", "hulls_union", "aero_all_38", "aero_external_28"]
    arr = np.array([env[k] for k in keys])
    xs = np.arange(len(keys)); w = 0.26
    ax.bar(xs - w, arr[:, 0], w, label="X up/height", color="#f97316")
    ax.bar(xs, arr[:, 1], w, label="Y span", color="#16a34a")
    ax.bar(xs + w, arr[:, 2], w, label="Z length", color="#2563eb")
    for i in range(len(keys)):
        for j, off in enumerate((-w, 0, w)):
            ax.text(xs[i] + off, arr[i, j] + 0.18, f"{arr[i, j]:.2f}", ha="center", va="bottom", fontsize=5.8)
    ax.set_xticks(xs); ax.set_xticklabels(labels, fontsize=7)
    ax.set_ylabel("extent (m)", fontsize=8); ax.set_ylim(0, 21)
    ax.set_title("(d) Envelope consistency (X / Y / Z)", fontsize=10)
    ax.legend(fontsize=6.5); ax.grid(True, axis="y", alpha=0.25); ax.tick_params(axis="y", labelsize=7)

    # (e) area budgets: two compact panels (planform area and drag/wave area)
    sub = gs[1, 1].subgridspec(2, 1, height_ratios=(1.0, 1.15), hspace=0.55)
    b = summary["budgets"]
    ax = fig.add_subplot(sub[0, 0])
    cats = ["fixed wing", "flap", "aileron", "slat", "stabilator", "fin+rudder", "LEX", "speed brake"]
    lift_vals = [b["fixed_wing_area"], b["flap_area"], b["aileron_area"], b["slat_area"],
                 b["stabilator_area"], b["fin_rudder_area"], b["lex_area"], b["speed_brake_area"]]
    cols = ["#2563eb", "#38bdf8", "#06b6d4", "#14b8a6", "#f97316", "#eab308", "#8b5cf6", "#ec4899"]
    yy = np.arange(len(cats))
    ax.barh(yy, lift_vals, color=cols, alpha=0.9)
    for i, v in enumerate(lift_vals):
        ax.text(v + 0.3, i, f"{v:.2f}", va="center", fontsize=6.2)
    ax.set_yticks(yy); ax.set_yticklabels(cats, fontsize=6.8); ax.invert_yaxis()
    ax.set_xlim(0, 30)
    ax.set_xlabel("planform area (m²)", fontsize=7.5)
    ax.set_title("(e) Area budgets: planform (top) / clean drag + wave (bottom)", fontsize=9.5)
    ax.grid(True, axis="x", alpha=0.25); ax.tick_params(axis="x", labelsize=6.5)

    ax = fig.add_subplot(sub[1, 0])
    kinds = ["Fuselage", "Nozzle", "Intake", "LERX", "Wing", "Flap", "Aileron", "Slat",
             "Stabilator", "VerticalTail", "Rudder", "Other"]
    drag_by_kind = [sum(c["drag_area_m2"] for c in comps_rows if c["kind"] == k and not (c["gear"] or c["hook"]))
                    for k in kinds]
    wave_by_kind = [sum(c["wave_area_m2"] for c in comps_rows if c["kind"] == k) for k in kinds]
    xx = np.arange(len(kinds)); w = 0.4
    ax.bar(xx - w / 2, drag_by_kind, w, color="#dc2626", label="clean drag area")
    ax.bar(xx + w / 2, wave_by_kind, w, color="#7c3aed", label="wave-drag area")
    ax.set_xticks(xx); ax.set_xticklabels(kinds, rotation=50, ha="right", fontsize=6.2)
    ax.set_ylabel("area (m²)", fontsize=7.5); ax.tick_params(axis="y", labelsize=6.5)
    ax.legend(fontsize=6.2, loc="upper left", ncol=2)
    ax.grid(True, axis="y", alpha=0.25)

    # (f) scorecard
    ax = fig.add_subplot(gs[1, 2]); ax.axis("off")
    cov = summary["coverage"]; cc = summary["component_counts"]; rb = summary["rigid_body"]
    lines = [
        "F/A-18D MODEL CONSISTENCY SCORECARD",
        "",
        "COLLISION RIGID BODY · 21 convex hulls (strict L/R mirror)",
        f"  volume {summary['hull_volume_m3']:.2f} m³ vs single box {summary['single_box_volume_m3']:.1f} m³ ({100*summary['hull_volume_m3']/summary['single_box_volume_m3']:.1f}%)",
        f"  source vertex coverage {100*cov['inside_fraction']:.2f}%",
        f"  max outside {cov['max_outside_m']*1000:.1f} mm · p99 {cov['p99_outside_m']*1000:.1f} mm · mirror {summary['symmetry_max_error_m']:.1e} m",
        f"  hull bbox  {env['hulls_union'][0]:.3f} × {env['hulls_union'][1]:.3f} × {env['hulls_union'][2]:.3f} m (= source)",
        "",
        "PHYSICAL RIGID BODY",
        f"  mass {rb['dry_mass_kg']:.0f} dry + {rb['fuel_kg']:.0f} fuel = {rb['wet_mass_kg']:.0f} kg",
        f"  CG ({rb['com_m'][0]:.2f}, {rb['com_m'][1]:.2f}, {rb['com_m'][2]:.2f}) m · wing AC z={rb['wing_ac_m'][2]:.3f} m",
        f"  inertia dry (k kg·m²): {rb['inertia_dry_kgm2'][0]/1000:.1f} / {rb['inertia_dry_kgm2'][1]/1000:.1f} / {rb['inertia_dry_kgm2'][2]/1000:.1f}",
        f"  inertia wet (k kg·m²): {rb['inertia_wet_kgm2'][0]/1000:.1f} / {rb['inertia_wet_kgm2'][1]/1000:.1f} / {rb['inertia_wet_kgm2'][2]/1000:.1f}",
        f"  4 wheel contacts · track {rb['wheel_track_m']} m · wheelbase {rb['wheelbase_m']} m",
        "",
        f"AERO PARTITION · 38 boxes = {cc['external_airframe']} airframe + {cc['pylons']} pylon + {cc['virtual_drag']} virtual",
        f"  lift {b['lift_area_total']:.2f} m² = {b['fixed_wing_area']:.2f} wing + {b['flap_area']:.2f} flap + {b['aileron_area']:.2f} aileron + {b['slat_area']:.2f} slat",
        f"  stabilator {b['stabilator_area']:.2f} · fin+rudder {b['fin_rudder_area']:.3f} · LEX {b['lex_area']:.3f} m²",
        f"  clean drag {b['drag_area_clean']:.3f} m² · wave {b['wave_area_total']:.3f} m² · side {b['side_area_total']:.1f} m²",
        f"  box→hull overlap: external {100*summary['mean_box_inside_hull_frac']['external_28']:.1f}% · all 38 {100*summary['mean_box_inside_hull_frac']['all_38']:.1f}%",
        f"  aero external bbox {env['aero_external_28'][0]:.2f} × {env['aero_external_28'][1]:.2f} × {env['aero_external_28'][2]:.2f} m",
        "  → aero boxes are layout/load proxies, not a tight watertight MLO;",
        "    SU2 therefore tests the 28 external boxes as separate Euler walls.",
    ]
    ax.text(0.0, 1.0, "\n".join(lines), fontsize=7.3, va="top", ha="left", family="DejaVu Sans Mono",
            linespacing=1.42)
    fig.suptitle("F/A-18D geometry, collision rigid body and aero-partition consistency audit", fontsize=13, y=0.985)
    fig.subplots_adjust(left=0.07, right=0.985, top=0.93, bottom=0.075)
    p = OUT / "FA18D_MODEL_CONSISTENCY.png"
    fig.savefig(p, dpi=150)
    plt.close(fig)
    print("wrote", p)


HULLS = []
HULLS_JSON = None
if __name__ == "__main__":
    HULLS_JSON, HULLS = load_hulls()
    comps = mr.fa18_components()
    summary = compute_consistency(HULLS_JSON, HULLS)
    json_out = OUT / "geometry_consistency.json"
    json_out.parent.mkdir(parents=True, exist_ok=True)
    json_out.write_text(json.dumps(summary, indent=1), encoding="utf-8")
    print("wrote", json_out)
    src_pts = source_points_part_frame()
    fig_stack(src_pts, comps, HULLS, summary)
    fig_3d(src_pts, comps, HULLS, summary)
    fig_consistency(summary)
