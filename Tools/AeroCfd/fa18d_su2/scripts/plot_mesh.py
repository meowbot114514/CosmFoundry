"""Plot the FA18D half-fine SU2 mesh: wall markers, zoomed boundary mesh, marker counts."""
from __future__ import annotations

import os
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.collections import PolyCollection
from matplotlib.patches import Patch
import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = Path(__file__).resolve().parents[4]
WORK = Path(os.environ.get("SU2_FA18_WORK", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_fa18d"))
OUT = Path(os.environ.get("FA18D_GEOM_DIR", ROOT / "Docs/Verification"))

_s1 = WORK / "cases/full/half_fine/mesh.surface.npz"
_s2 = WORK / "cases/full/half_fine.surface.npz"
SURF = _s1 if _s1.exists() else _s2
_m1 = WORK / "cases/full/half_fine/mesh.meta.txt"
_m2 = WORK / "cases/full/half_fine.meta.txt"
META = _m1 if _m1.exists() else _m2


def marker_color(n):
    if n == "symmetry":
        return "#bfdbfe"
    if n == "farfield":
        return "#e5e7eb"
    if n.startswith("Fuselage") or n.startswith("Nozzle"):
        return "#64748b"
    if n.startswith("Intake") or n.startswith("LEX"):
        return "#8b5cf6"
    if n.startswith("Wing") or n.startswith("Flap") or n.startswith("Aileron") or n.startswith("Slat"):
        return "#2563eb" if n.startswith("Wing") else "#0ea5e9"
    if n.startswith("Stabilator"):
        return "#f97316"
    if n.startswith("VerticalTail") or n.startswith("Rudder"):
        return "#eab308"
    return "#94a3b8"


def cat_color(n):
    if n == "symmetry":
        return "#bfdbfe"
    if n.startswith("Fuselage") or n.startswith("Nozzle"):
        return "#64748b"
    if n.startswith("Intake") or n.startswith("LEX"):
        return "#8b5cf6"
    if n.startswith("Wing"):
        return "#2563eb"
    if n.startswith("Flap") or n.startswith("Aileron") or n.startswith("Slat"):
        return "#0ea5e9"
    if n.startswith("Stabilator"):
        return "#f97316"
    if n.startswith("VerticalTail") or n.startswith("Rudder"):
        return "#eab308"
    return "#94a3b8"


def main():
    z = np.load(SURF, allow_pickle=True)
    names = z["names"].astype(str)
    tris = z["tris"].astype(float)
    meta = {}
    for line in META.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            meta[k] = v
    wall_mask = names != "farfield"
    fig = plt.figure(figsize=(17.5, 6.0))

    # (a) top view of half-model surface triangles (SU2 frame: x streamwise, y span, z up)
    ax = fig.add_subplot(1, 3, 1)
    sym = names == "symmetry"
    polys = tris[sym][:, :, [1, 0]] * np.array([1.0, -1.0])
    ax.add_collection(PolyCollection(polys, facecolors="#dbeafe", edgecolors="#93c5fd", linewidths=0.08, alpha=0.55))
    for n in [m for m in meta.get("markers", "").split(",") if m and m != "farfield"]:
        if n == "symmetry":
            continue
        sel = names == n
        P = tris[sel][:, :, [1, 0]] * np.array([1.0, -1.0])
        ax.add_collection(PolyCollection(P, facecolors=marker_color(n), edgecolors=marker_color(n),
                                         linewidths=0.08, alpha=0.92))
    ax.set_xlim(-6.2, 6.2); ax.set_ylim(-9.4, 9.4); ax.set_aspect("equal")
    ax.set_xlabel("Y right span (m)  [SU2 y]", fontsize=8)
    ax.set_ylabel("-X streamwise (m)  [nose +]", fontsize=8)
    ax.set_title("(a) half-model wall + symmetry triangles\n(markers colored by component group)", fontsize=9.5)
    ax.grid(True, alpha=0.2); ax.tick_params(labelsize=7)
    ax.text(0.02, 0.02, f"nodes {meta.get('nodes')} · tets {meta.get('tets')}\nwall markers {len([m for m in meta['markers'].split(',') if m not in ('farfield','symmetry')])} · unmatched {meta.get('unmatched','0')}",
            transform=ax.transAxes, fontsize=7, va="bottom", bbox=dict(fc="white", ec="#cbd5e1", alpha=0.9, pad=3))

    # (b) zoom on boundary triangles around the wing root / intake / LEX region
    ax = fig.add_subplot(1, 3, 2)
    x = tris[:, :, 0]; y = tris[:, :, 1]
    cx = x.mean(axis=1); cy = y.mean(axis=1)
    zoom = (names != "farfield") & (x.min(axis=1) > 0.4) & (x.max(axis=1) < 4.6) & (y.min(axis=1) > -0.2) & (y.max(axis=1) < 2.6)
    for i in np.where(zoom)[0]:
        n = names[i]
        if n == "symmetry":
            fc, ec, lw = "#eff6ff", "#93c5fd", 0.25
        else:
            fc = marker_color(n); ec = "#1f2937"; lw = 0.22
        tri = tris[i]
        ax.fill(tri[:, 0], tri[:, 1], facecolor=fc, edgecolor=ec, linewidth=lw, alpha=0.72 if n != "symmetry" else 0.6)
    ax.set_xlim(0.4, 4.6); ax.set_ylim(-0.2, 2.6); ax.set_aspect("equal")
    ax.set_xlabel("X streamwise (m)  [SU2 x = -Z body; nose negative]", fontsize=8)
    ax.set_ylabel("Y right span (m)", fontsize=8)
    ax.set_title("(b) zoom: boundary surface mesh near wing root / LEX / intake\n(half model, symmetry plane y=0 at bottom)", fontsize=9.5)
    ax.grid(True, alpha=0.2); ax.tick_params(labelsize=7)

    # (c) boundary triangle counts by marker
    ax = fig.add_subplot(1, 3, 3)
    wall_names = [m for m in meta["markers"].split(",") if m not in ("farfield", "symmetry")]
    counts = [(n, int((names == n).sum())) for n in wall_names]
    counts.sort(key=lambda t: t[1])
    yy = np.arange(len(counts))
    ax.barh(yy, [c for _, c in counts], color=[marker_color(n) for n, _ in counts], alpha=0.9)
    ax.set_yticks(yy); ax.set_yticklabels([n for n, _ in counts], fontsize=6.5)
    for i, (_, c) in enumerate(counts):
        ax.text(c + 4, i, str(c), va="center", fontsize=6)
    ax.set_xlabel("boundary triangles", fontsize=8)
    ax.set_title("(c) wall triangles per component marker", fontsize=9.5)
    ax.grid(True, axis="x", alpha=0.25); ax.tick_params(axis="x", labelsize=7)
    ax.set_xlim(0, max(c for _, c in counts) * 1.18)

    handles = [Patch(facecolor="#64748b", label="fuselage/nozzle"), Patch(facecolor="#8b5cf6", label="intake/LEX"),
               Patch(facecolor="#2563eb", label="wing"), Patch(facecolor="#0ea5e9", label="flap/aileron/slat"),
               Patch(facecolor="#f97316", label="stabilator"), Patch(facecolor="#eab308", label="fin/rudder"),
               Patch(facecolor="#dbeafe", edgecolor="#93c5fd", label="symmetry plane")]
    fig.legend(handles=handles, loc="lower center", ncol=7, fontsize=7.5, frameon=False, bbox_to_anchor=(0.5, 0.0))
    fig.suptitle(f"F/A-18D SU2 half-fine mesh: 28 external aero boxes, h_wall {meta.get('hwall')} m, R {meta.get('R')} m, {meta.get('tets')} tets",
                 fontsize=12.5, y=0.99)
    fig.tight_layout(rect=(0, 0.06, 1, 0.94))
    p = OUT / "FA18D_SU2_mesh.png"
    fig.savefig(p, dpi=150)
    plt.close(fig)
    print("wrote", p)


if __name__ == "__main__":
    main()
