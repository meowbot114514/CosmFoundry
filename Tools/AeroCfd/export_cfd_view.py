#!/usr/bin/env python3
"""Convert an offline SU2 cylinder run into the compact CFD view dataset.

Reads the ASCII legacy VTK output written by SU2 (``surface.vtk`` and
``vol_solution.vtk`` when ``OUTPUT_FILES`` contains ``PARAVIEW_ASCII`` and
``VOLUME_OUTPUT`` contains ``PRIMITIVE``), plus the case ``.cfg`` and
``history.csv``.  Writes one ``<case>.cfd.json`` file consumed by both Aero Lab
and Aero Monitor.

This is a post-processing/visualization helper, not a CFD solver.  It assumes
the structured O-grid produced by ``smoke_cylinder2d.py`` (ring-major points).
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import sys
from pathlib import Path

GAMMA = 1.4
GAS_R = 287.058
ROOT = Path(__file__).resolve().parent
REPO = ROOT.parent.parent


def parse_su2_vtk(path: Path):
    """Parse point coordinates and POINT_DATA fields from a legacy ASCII VTK file."""
    if not path.exists():
        raise FileNotFoundError(path)
    tokens = path.read_text(encoding="utf-8", errors="replace").split()
    n = len(tokens)
    i = 0
    points = None
    fields = {}
    point_count = 0
    while i < n:
        tok = tokens[i]
        if tok == "POINTS":
            count = int(tokens[i + 1])
            values = [float(v) for v in tokens[i + 3 : i + 3 + 3 * count]]
            if len(values) != 3 * count:
                raise ValueError(f"{path}: truncated POINTS")
            points = [(values[3 * k], values[3 * k + 1], values[3 * k + 2]) for k in range(count)]
            i += 3 + 3 * count
        elif tok == "POINT_DATA":
            point_count = int(tokens[i + 1])
            i += 2
        elif tok == "SCALARS":
            name = tokens[i + 1]
            dtype = tokens[i + 2]
            j = i + 3
            ncomp = 1
            if j < n and tokens[j].lstrip("+-").isdigit():
                ncomp = int(tokens[j])
                j += 1
            if j + 1 < n and tokens[j] == "LOOKUP_TABLE":
                j += 2
            count = point_count or (len(points) if points else 0)
            total = count * ncomp
            values = [float(v) for v in tokens[j : j + total]]
            if len(values) != total:
                raise ValueError(f"{path}: truncated SCALARS {name}")
            fields[name] = values if ncomp == 1 else [values[k * ncomp : (k + 1) * ncomp] for k in range(count)]
            i = j + total
        elif tok == "VECTORS":
            name = tokens[i + 1]
            dtype = tokens[i + 2]
            j = i + 3
            count = point_count or (len(points) if points else 0)
            total = count * 3
            values = [float(v) for v in tokens[j : j + total]]
            if len(values) != total:
                raise ValueError(f"{path}: truncated VECTORS {name}")
            fields[name] = [(values[3 * k], values[3 * k + 1], values[3 * k + 2]) for k in range(count)]
            i = j + total
        elif tok in ("CELLS", "CELL_TYPES"):
            count = int(tokens[i + 1])
            if tok == "CELL_TYPES":
                i += 2 + count
            else:
                # Legacy CELLS header is "CELLS n size" where size counts n plus all point indices.
                j = i + 3
                consumed = 0
                while consumed < count and j < n:
                    m = int(tokens[j])
                    j += 1 + m
                    consumed += 1
                i = j
        else:
            i += 1
    if points is None:
        raise ValueError(f"{path}: no POINTS block")
    return points, fields


def read_cfg(path: Path):
    cfg = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if not s or s.startswith("%") or "=" not in s:
            continue
        key, value = s.split("=", 1)
        cfg[key.strip()] = value.strip()
    return cfg


def find_one(directory: Path, pattern: str):
    files = sorted(directory.glob(pattern))
    if not files:
        raise FileNotFoundError(f"no {pattern} in {directory}")
    return files[0]


def bilinear(field, ncirc, nrad, radii, theta, r_target):
    """Interpolate a per-node scalar at polar (theta, r) on the structured O-grid."""
    if r_target <= radii[0] or r_target > radii[-1]:
        return None
    j = 0
    while j + 1 < len(radii) and radii[j + 1] < r_target:
        j += 1
    j = min(j, len(radii) - 2)
    fr = (r_target - radii[j]) / (radii[j + 1] - radii[j]) if radii[j + 1] > radii[j] else 0.0
    fr = max(0.0, min(1.0, fr))
    t = (theta / (2.0 * math.pi)) * ncirc
    i0 = int(math.floor(t)) % ncirc
    i1 = (i0 + 1) % ncirc
    fi = t - math.floor(t)
    v00 = field[j * ncirc + i0]
    v01 = field[j * ncirc + i1]
    v10 = field[(j + 1) * ncirc + i0]
    v11 = field[(j + 1) * ncirc + i1]
    v0 = v00 * (1.0 - fi) + v01 * fi
    v1 = v10 * (1.0 - fi) + v11 * fi
    return v0 * (1.0 - fr) + v1 * fr


def marching_squares(values, nx, ny, x0, dx, y0, dy, level):
    """Return flat segment list [x1,y1,x2,y2,...] for one contour level."""
    segments = []

    def interp(va, vb, pa, pb):
        if va == vb:
            return ((pa[0] + pb[0]) * 0.5, (pa[1] + pb[1]) * 0.5)
        t = (level - va) / (vb - va)
        t = max(0.0, min(1.0, t))
        return (pa[0] + (pb[0] - pa[0]) * t, pa[1] + (pb[1] - pa[1]) * t)

    for j in range(ny - 1):
        for i in range(nx - 1):
            corners = [
                (j * nx + i, (x0 + i * dx, y0 + j * dy)),
                (j * nx + i + 1, (x0 + (i + 1) * dx, y0 + j * dy)),
                ((j + 1) * nx + i + 1, (x0 + (i + 1) * dx, y0 + (j + 1) * dy)),
                ((j + 1) * nx + i, (x0 + i * dx, y0 + (j + 1) * dy)),
            ]
            vals = [values[k] for k, _ in corners]
            if any(v is None for v in vals):
                continue
            pts = [p for _, p in corners]
            inside = [vals[k] >= level for k in range(4)]
            if all(inside) or not any(inside):
                continue
            crossings = []
            for e in range(4):
                a, b = e, (e + 1) % 4
                if inside[a] != inside[b]:
                    crossings.append(interp(vals[a], vals[b], pts[a], pts[b]))
            if len(crossings) == 2:
                segments.extend([crossings[0][0], crossings[0][1], crossings[1][0], crossings[1][1]])
            elif len(crossings) == 4:
                # Ambiguous saddle: pair consecutive crossings.
                for k in (0, 2):
                    segments.extend([crossings[k][0], crossings[k][1], crossings[k + 1][0], crossings[k + 1][1]])
    return segments


def stitch_polylines(segments, ndigits=5):
    """Join marching-squares segments into polylines (flat [x1,y1,x2,y2,...] lists)."""
    if not segments:
        return []
    key = lambda x, y: (round(x, ndigits), round(y, ndigits))
    adjacency = {}
    parsed = []
    for idx, (x1, y1, x2, y2) in enumerate(segments):
        a, b = key(x1, y1), key(x2, y2)
        parsed.append((a, b))
        adjacency.setdefault(a, []).append((idx, b))
        adjacency.setdefault(b, []).append((idx, a))
    used = set()
    polylines = []

    def walk(prev, cur):
        pts = [prev, cur]
        while True:
            nxt = None
            for seg_idx, other in adjacency.get(cur, []):
                if seg_idx not in used:
                    nxt = (seg_idx, other)
                    break
            if nxt is None:
                break
            used.add(nxt[0])
            pts.append(nxt[1])
            cur = nxt[1]
        return pts

    for idx, (a, b) in enumerate(parsed):
        if idx in used:
            continue
        used.add(idx)
        forward = walk(a, b)
        back = []
        cur = a
        while True:
            nxt = None
            for seg_idx, other in adjacency.get(cur, []):
                if seg_idx not in used:
                    nxt = (seg_idx, other)
                    break
            if nxt is None:
                break
            used.add(nxt[0])
            back.append(nxt[1])
            cur = nxt[1]
        pts = list(reversed(back)) + forward
        flat = []
        for px, py in pts:
            flat.extend([round(px, ndigits), round(py, ndigits)])
        if len(flat) >= 4:
            polylines.append(flat)
    return polylines


def convert(run_dir: Path, out_file: Path, case: str, title: str,
            nx=73, ny=65, x_min=-2.0, x_max=2.5, y_min=-2.0, y_max=2.0,
            cut_y_over_d=0.75, notes: str = ""):
    run_dir = Path(run_dir)
    cfg_path = find_one(run_dir, "*.cfg")
    cfg = read_cfg(cfg_path)
    volume_vtk = find_one(run_dir, "vol_solution.vtk")
    history_csv = find_one(run_dir, "history.csv")
    surface_vtk = run_dir / "surface.vtk"
    surface_csv = run_dir / "surface.csv"

    mach_inf = float(cfg.get("MACH_NUMBER", "2.0"))
    alpha = float(cfg.get("AOA", "0.0"))
    ref_length = float(cfg.get("REF_LENGTH", "1.0"))
    reynolds = float(cfg.get("REYNOLDS_NUMBER", "0"))

    vol_pts, vol_fields = parse_su2_vtk(volume_vtk)
    if surface_vtk.exists():
        surf_pts, surf_fields = parse_su2_vtk(surface_vtk)
        ncirc = len(surf_pts)
    elif surface_csv.exists():
        # Fallback: wall ring is the first ring of the structured O-grid; full wall
        # primitive fields are available in vol_solution.vtk.
        rows_wall = []
        with surface_csv.open("r", encoding="utf-8", errors="replace") as fh:
            for row in csv.DictReader(fh):
                rows_wall.append(row)
        ncirc = len(rows_wall)
        surf_pts = vol_pts[:ncirc]
        surf_fields = {
            "Mach": vol_fields["Mach"][:ncirc],
            "Pressure_Coefficient": vol_fields["Pressure_Coefficient"][:ncirc],
        }
    else:
        raise FileNotFoundError(f"neither surface.vtk nor surface.csv in {run_dir}")

    for required in ("Mach", "Pressure_Coefficient"):
        if required not in surf_fields:
            raise ValueError(f"surface output missing {required}; add PARAVIEW_ASCII and PRIMITIVE output")
        if required not in vol_fields:
            raise ValueError(f"vol_solution.vtk missing {required}; add PARAVIEW_ASCII and PRIMITIVE output")

    # Structured O-grid layout inferred from the wall point count (first ring).
    if len(vol_pts) % ncirc != 0:
        raise ValueError(f"volume point count {len(vol_pts)} not a multiple of wall points {ncirc}")
    nrad = len(vol_pts) // ncirc - 1
    if nrad < 2:
        raise ValueError("volume grid has too few radial layers")
    radii = []
    for j in range(nrad + 1):
        ring = vol_pts[j * ncirc : (j + 1) * ncirc]
        radii.append(sum(math.sqrt(p[0] * p[0] + p[1] * p[1]) for p in ring) / ncirc)
    radius_m = radii[0]
    diameter_m = 2.0 * radius_m
    mesh_cells = nrad * ncirc

    vol_mach = vol_fields["Mach"]
    vol_cp = vol_fields["Pressure_Coefficient"]

    # Surface data around the body (ring 0), sorted by polar angle 0..360.
    surface = []
    for k, p in enumerate(surf_pts):
        theta = math.degrees(math.atan2(p[1], p[0])) % 360.0
        surface.append({
            "theta_deg": round(theta, 4),
            "x_over_d": round(p[0] / diameter_m, 6),
            "y_over_d": round(p[1] / diameter_m, 6),
            "cp": round(surf_fields["Pressure_Coefficient"][k], 6),
            "mach": round(max(0.0, surf_fields["Mach"][k]), 6),
        })
    surface.sort(key=lambda item: item["theta_deg"])
    cp_vals = [item["cp"] for item in surface]
    surf_mach = [item["mach"] for item in surface]

    # Regular Cartesian field grid normalized by diameter D.
    xs = [x_min + (x_max - x_min) * i / (nx - 1) for i in range(nx)]
    ys = [y_min + (y_max - y_min) * j / (ny - 1) for j in range(ny)]
    field_mach = []
    field_cp = []
    body_r = radius_m / diameter_m
    for y in ys:
        for x in xs:
            r_d = math.hypot(x, y)
            if r_d <= body_r * 1.0005:
                field_mach.append(None)
                field_cp.append(None)
                continue
            theta = math.atan2(y, x)
            if theta < 0.0:
                theta += 2.0 * math.pi
            m = bilinear(vol_mach, ncirc, nrad, radii, theta, r_d * diameter_m)
            cp = bilinear(vol_cp, ncirc, nrad, radii, theta, r_d * diameter_m)
            field_mach.append(round(max(0.0, m), 6) if m is not None else None)
            field_cp.append(round(cp, 6) if cp is not None else None)

    valid_mach = [v for v in field_mach if v is not None]
    valid_cp = [v for v in field_cp if v is not None]
    # Contours: deterministic levels spanning the field Mach range.
    target_levels = [0.3, 0.6, 1.0, 1.5, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0]
    m_lo = min(valid_mach) if valid_mach else 0.0
    m_hi = max(valid_mach) if valid_mach else mach_inf
    levels = [lv for lv in target_levels if m_lo + 0.08 * (m_hi - m_lo) < lv < m_hi - 0.02 * (m_hi - m_lo)]
    if len(levels) < 4:
        levels = [m_lo + (m_hi - m_lo) * f for f in (0.15, 0.30, 0.45, 0.60, 0.75, 0.90)]
    levels = sorted(set(round(lv, 5) for lv in levels))
    dx = xs[1] - xs[0]
    dy = ys[1] - ys[0]
    contours = []
    for lv in levels:
        segs = marching_squares(field_mach, nx, ny, x_min, dx, y_min, dy, lv)
        contours.append({
            "level": lv,
            "major": abs(lv - 1.0) < 1.0e-6,
            "polylines": stitch_polylines([tuple(segs[k : k + 4]) for k in range(0, len(segs), 4)]),
        })

    # Horizontal cut line above the body (constant y/D): Mach vs x/D.
    cut_y = cut_y_over_d
    cut_points = []
    for i, x in enumerate(xs):
        r_d = math.hypot(x, cut_y)
        if r_d <= body_r * 1.0005:
            continue
        theta = math.atan2(cut_y, x)
        if theta < 0.0:
            theta += 2.0 * math.pi
        m = bilinear(vol_mach, ncirc, nrad, radii, theta, r_d * diameter_m)
        if m is not None:
            cut_points.append([round(x, 5), round(max(0.0, m), 5)])

    # Convergence history: subsample CD vs iteration.
    rows = []
    with history_csv.open("r", encoding="utf-8", errors="replace") as fh:
        reader = csv.DictReader(fh)
        for row in reader:
            clean = {k.strip().strip('"'): v.strip() for k, v in row.items() if k is not None}
            if clean.get("CD"):
                rows.append(clean)
    convergence = []
    if rows:
        stride = max(1, len(rows) // 80)
        picked = list(range(1, len(rows), stride))
        if (len(rows) - 1) not in picked:
            picked.append(len(rows) - 1)
        if 0 not in picked:
            picked.insert(0, 0)
        for idx in picked:
            r = rows[idx]
            convergence.append([idx, round(float(r["CD"]), 6)])
        final = rows[-1]
        final_cd = float(final["CD"])
        final_cl = float(final.get("CL", "0") or 0.0)
        iterations = len(rows)
    else:
        final_cd = 0.0
        final_cl = 0.0
        iterations = 0
    # Local "final" point if requested iterations didn't reach convergence.

    dataset = {
        "format": "cosmfoundry.cfd.view.v1",
        "case": case,
        "title": title,
        "shape": "cylinder2d",
        "solver": "SU2 v8.6.0 Harrier RANS SST",
        "scheme": f"{cfg.get('CONV_NUM_METHOD_FLOW', 'ROE')} MUSCL / Euler implicit / CFL {cfg.get('CFL_NUMBER', '?')}",
        "source_cfg": cfg_path.name,
        "provenance": "Offline SU2 RANS surface/field post-processed by Tools/AeroCfd/export_cfd_view.py; canonical reference article, not live vessel data.",
        "notes": notes,
        "mach": mach_inf,
        "alpha_deg": alpha,
        "reynolds": reynolds,
        "mesh_cells": mesh_cells,
        "iterations": iterations,
        "final_cd": round(final_cd, 6),
        "final_cl": round(final_cl, 8),
        "cp_min": round(min(cp_vals), 6) if cp_vals else 0.0,
        "cp_max": round(max(cp_vals), 6) if cp_vals else 0.0,
        "mach_min": round(m_lo, 6),
        "mach_max": round(m_hi, 6),
        "surface_mach_min": round(min(surf_mach), 6) if surf_mach else 0.0,
        "surface_mach_max": round(max(surf_mach), 6) if surf_mach else 0.0,
        "ref_diameter_m": diameter_m,
        "radius_m": radius_m,
        "field": {
            "x_min": x_min, "x_max": x_max, "y_min": y_min, "y_max": y_max,
            "nx": nx, "ny": ny,
            "mach_index": 0,
            "mach": field_mach,
            "cp": field_cp,
        },
        "contours": contours,
        "surface": surface,
        "cutline": {"y_over_d": cut_y, "x_over_d": [p[0] for p in cut_points], "mach": [p[1] for p in cut_points]},
        "convergence": convergence,
    }
    out_file.parent.mkdir(parents=True, exist_ok=True)
    out_file.write_text(json.dumps(dataset, separators=(",", ":")) + "\n", encoding="utf-8")
    return dataset


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--run-dir", required=True, help="SU2 run output directory")
    ap.add_argument("--out", required=True, help="output .cfd.json file or directory")
    ap.add_argument("--case", default="cylinder_m2")
    ap.add_argument("--title", default="")
    ap.add_argument("--nx", type=int, default=73)
    ap.add_argument("--ny", type=int, default=65)
    ap.add_argument("--x-min", type=float, default=-2.0)
    ap.add_argument("--x-max", type=float, default=2.5)
    ap.add_argument("--y-min", type=float, default=-2.0)
    ap.add_argument("--y-max", type=float, default=2.0)
    ap.add_argument("--cut-y", type=float, default=0.75)
    ap.add_argument("--notes", default="")
    args = ap.parse_args(argv)
    out = Path(args.out)
    if out.is_dir() or out.suffix == "":
        out = out / f"{args.case}.cfd.json"
    title = args.title or args.case
    ds = convert(Path(args.run_dir), out, args.case, title, nx=args.nx, ny=args.ny,
                 x_min=args.x_min, x_max=args.x_max, y_min=args.y_min, y_max=args.y_max,
                 cut_y_over_d=args.cut_y, notes=args.notes)
    print(f"wrote {out} ({out.stat().st_size} bytes): case={ds['case']} M={ds['mach']} "
          f"cells={ds['mesh_cells']} iters={ds['iterations']} CD={ds['final_cd']} "
          f"Cp=[{ds['cp_min']},{ds['cp_max']}] fieldMach=[{ds['mach_min']},{ds['mach_max']}] "
          f"surface={len(ds['surface'])} contours={len(ds['contours'])}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
