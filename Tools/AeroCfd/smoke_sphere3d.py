#!/usr/bin/env python3
"""Minimal SU2 3D smoke/benchmark case: flow around a sphere (cubed-sphere O-grid).

Generates a body-fitted all-hexahedral mesh (6 cubed-sphere patches x radial
layers), writes a SU2 v8.x RANS (SST) configuration, runs SU2_CFD with a
bounded OpenMP thread count and reports wall time, peak working set, per-cell
iteration cost and final CD.  This is a smoke/benchmark case, not a validated
production dataset.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path

from su2_common import (DEFAULT_PRESSURE_PA, DEFAULT_TEMPERATURE_K, find_su2,
                        freestream_reynolds, read_history, run_su2, solve_stretch,
                        write_json)

ROOT = Path(__file__).resolve().parent

# Cube faces as (e1, e2); outward normal = e1 x e2.
FACES = [
    ((0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),    # +X
    ((0.0, -1.0, 0.0), (0.0, 0.0, 1.0)),   # -X
    ((-1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),   # +Y
    ((1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),    # -Y
    ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0)),    # +Z
    ((1.0, 0.0, 0.0), (0.0, -1.0, 0.0)),   # -Z
]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _norm(a):
    return math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])


def write_sphere_mesh(path: Path, radius=0.5, rfar=15.0, n=12, nrad=24, first_cell=2.0e-5):
    """All-hexa cubed-sphere O-grid: 6*n^2 surface quads x nrad radial layers."""
    path.parent.mkdir(parents=True, exist_ok=True)
    stretch = solve_stretch(nrad, radius, rfar, first_cell)
    radii = []
    for j in range(nrad + 1):
        f = math.expm1(stretch * j / nrad) / math.expm1(stretch)
        radii.append(radius + (rfar - radius) * f)

    points = []
    point_keys = {}

    def get_point_id(p):
        key = (round(p[0] * 1e9), round(p[1] * 1e9), round(p[2] * 1e9))
        pid = point_keys.get(key)
        if pid is None:
            pid = len(points)
            point_keys[key] = pid
            points.append(p)
        return pid

    # layer_ids[j][face][i][k] where i indexes e1 and k indexes e2, both 0..n.
    layer_ids = []
    for j in range(nrad + 1):
        r = radii[j]
        faces_ids = []
        for (e1, e2) in FACES:
            nrm = _cross(e1, e2)
            grid = []
            for i in range(n + 1):
                u = -1.0 + 2.0 * i / n
                row = []
                for k in range(n + 1):
                    v = -1.0 + 2.0 * k / n
                    cx = nrm[0] + u * e1[0] + v * e2[0]
                    cy = nrm[1] + u * e1[1] + v * e2[1]
                    cz = nrm[2] + u * e1[2] + v * e2[2]
                    inv = r / math.sqrt(cx * cx + cy * cy + cz * cz)
                    row.append(get_point_id((cx * inv, cy * inv, cz * inv)))
                grid.append(row)
            faces_ids.append(grid)
        layer_ids.append(faces_ids)

    hexes = []
    for j in range(nrad):
        inner = layer_ids[j]
        outer = layer_ids[j + 1]
        for fi in range(6):
            gi = inner[fi]
            go = outer[fi]
            for i in range(n):
                for k in range(n):
                    a, b = gi[i][k], gi[i + 1][k]
                    c, d = gi[i + 1][k + 1], gi[i][k + 1]
                    e, f = go[i][k], go[i + 1][k]
                    g, h = go[i + 1][k + 1], go[i][k + 1]
                    hexes.append((a, b, c, d, e, f, g, h))

    lines = ["NDIME= 3\n", f"NELEM= {len(hexes)}\n"]
    for idx, (a, b, c, d, e, f, g, h) in enumerate(hexes):
        lines.append(f"12 {a} {b} {c} {d} {e} {f} {g} {h} {idx}\n")
    lines.append(f"NPOIN= {len(points)}\n")
    for idx, (x, y, z) in enumerate(points):
        lines.append(f"{x:.12e} {y:.12e} {z:.12e} {idx}\n")

    surface_quads = 6 * n * n
    lines.append("NMARK= 2\n")
    lines.append("MARKER_TAG= sphere\n")
    lines.append(f"MARKER_ELEMS= {surface_quads}\n")
    inner = layer_ids[0]
    for fi in range(6):
        g = inner[fi]
        for i in range(n):
            for k in range(n):
                # Reversed order so the boundary normal points out of the fluid (towards centre).
                lines.append(f"9 {g[i][k]} {g[i][k + 1]} {g[i + 1][k + 1]} {g[i + 1][k]}\n")
    lines.append("MARKER_TAG= farfield\n")
    lines.append(f"MARKER_ELEMS= {surface_quads}\n")
    outer = layer_ids[nrad]
    for fi in range(6):
        g = outer[fi]
        for i in range(n):
            for k in range(n):
                lines.append(f"9 {g[i][k]} {g[i + 1][k]} {g[i + 1][k + 1]} {g[i][k + 1]}\n")
    path.write_text("".join(lines), encoding="ascii")
    return {
        "points": len(points),
        "hexes": len(hexes),
        "surface_quads_per_marker": surface_quads,
        "stretch": stretch,
        "first_cell_m": radii[1] - radii[0],
        "far_radius_m": rfar,
        "radius_m": radius,
    }


def write_config(path: Path, mesh_name: str, mach: float, alpha: float, iters: int,
                 reynolds: float, ref_area: float, ref_length: float, cfl: float,
                 screen_every: int = 10):
    cfg = f"""% SU2 v8.x smoke/benchmark: 3D sphere, compressible RANS SST
SOLVER= RANS
KIND_TURB_MODEL= SST
MACH_NUMBER= {mach:g}
AOA= {alpha:g}
SIDESLIP_ANGLE= 0.0
FREESTREAM_PRESSURE= {DEFAULT_PRESSURE_PA}
FREESTREAM_TEMPERATURE= {DEFAULT_TEMPERATURE_K}
REF_DIMENSIONALIZATION= DIMENSIONAL
REF_AREA= {ref_area:.8g}
REF_LENGTH= {ref_length:g}
REYNOLDS_NUMBER= {reynolds:.6g}
REYNOLDS_LENGTH= {ref_length:g}
VISCOSITY_MODEL= SUTHERLAND
MU_REF= 1.716e-5
MU_T_REF= 273.15
SUTHERLAND_CONSTANT= 110.4

MARKER_FAR= ( farfield )
MARKER_HEATFLUX= ( sphere, 0.0 )
MARKER_PLOTTING= ( sphere )
MARKER_MONITORING= ( sphere )

NUM_METHOD_GRAD= GREEN_GAUSS
CFL_NUMBER= {cfl:g}
CFL_ADAPT= NO
ITER= {iters}
CONV_NUM_METHOD_FLOW= ROE
MUSCL_FLOW= YES
SLOPE_LIMITER_FLOW= VENKATAKRISHNAN
TIME_DISCRE_FLOW= EULER_IMPLICIT
LINEAR_SOLVER= FGMRES
LINEAR_SOLVER_PREC= ILU
LINEAR_SOLVER_ILU_FILL_IN= 0
LINEAR_SOLVER_ERROR= 1e-4
LINEAR_SOLVER_ITER= 10

MESH_FORMAT= SU2
MESH_FILENAME= {mesh_name}
OUTPUT_FILES= ( RESTART, SURFACE_CSV )
SCREEN_OUTPUT= ( INNER_ITER, RMS_DENSITY, RMS_MOMENTUM-X, RMS_MOMENTUM-Y, RMS_MOMENTUM-Z, RMS_ENERGY, DRAG, LIFT )
SCREEN_WRT_FREQ_INNER= {screen_every}
HISTORY_OUTPUT= ( ITER, RMS_RES, AERO_COEFF )
"""
    path.write_text(cfg, encoding="utf-8")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", default=str(ROOT.parent.parent / "Saved" / "TestReports" / "AeroCfd" / "smoke_sphere3d"))
    ap.add_argument("--mach", type=float, default=0.3)
    ap.add_argument("--alpha", type=float, default=0.0)
    ap.add_argument("--iter", type=int, default=50)
    ap.add_argument("--cfl", type=float, default=3.0)
    ap.add_argument("--threads", type=int, default=8)
    ap.add_argument("--n", type=int, default=12, help="cubed-sphere surface resolution (quads per face edge)")
    ap.add_argument("--nrad", type=int, default=24)
    ap.add_argument("--radius", type=float, default=0.5)
    ap.add_argument("--rfar", type=float, default=15.0)
    ap.add_argument("--first-cell", type=float, default=2.0e-5)
    ap.add_argument("--reynolds", type=float, default=None,
                    help="Re per diameter; default derived from Mach/sea-level/Sutherland")
    ap.add_argument("--su2-exe", default=None)
    ap.add_argument("--write-only", action="store_true")
    args = ap.parse_args(argv)

    exe = find_su2(args.su2_exe)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    mesh_path = out / "sphere3d.su2"
    cfg_path = out / f"sphere3d_M{args.mach:g}_A{args.alpha:g}.cfg"
    meta = write_sphere_mesh(mesh_path, radius=args.radius, rfar=args.rfar,
                             n=args.n, nrad=args.nrad, first_cell=args.first_cell)
    diameter = 2.0 * args.radius
    ref_area = math.pi * args.radius * args.radius
    reynolds = args.reynolds if args.reynolds else freestream_reynolds(args.mach, ref_length_m=diameter)
    write_config(cfg_path, mesh_path.name, args.mach, args.alpha, args.iter, reynolds,
                 ref_area, diameter, args.cfl)
    print(f"mesh: {meta['points']} points, {meta['hexes']} hexes, first cell {meta['first_cell_m']:.6g} m, "
          f"stretch={meta['stretch']:.3f} -> {mesh_path}")
    print(f"config -> {cfg_path} (Re={reynolds:.4g}, Mach={args.mach:g})")
    if args.write_only:
        return 0
    if not exe:
        print("SU2_CFD not found; pass --su2-exe <path> or set SU2_CFD_EXE / SU2_HOME")
        return 3

    print(f"run: {exe} -t {args.threads} {cfg_path.name} (cwd={out})")
    log_path = out / f"run_M{args.mach:g}_A{args.alpha:g}.log"
    history_path = out / "history.csv"
    run = run_su2(exe, cfg_path.name, out, args.threads, log_path, history_path,
                  stale_files=(history_path, out / "restart.dat", out / "surface.csv"))
    elapsed = run["wall_s"]
    hist = read_history(history_path)
    actual_iters = hist["iterations"] if hist else 0
    ms_per_iter = (elapsed * 1000.0 / actual_iters) if actual_iters else None
    us_per_cell_iter = None
    if actual_iters:
        us_per_cell_iter = elapsed * 1.0e6 / (actual_iters * meta["hexes"])
    last = hist["last"] if hist else {}
    print(f"exit={run['exit_code']} wall={elapsed:.3f} s peak_ws={run['peak_working_set_mib']:.1f} MiB "
          f"peak_private={run['peak_private_mib']:.1f} MiB threads={args.threads} "
          f"iter_req={args.iter} iter_done={actual_iters} ms_per_iter={ms_per_iter or 0:.3f} "
          f"us_per_cell_iter={us_per_cell_iter or 0:.4f}")
    for ln in run["tail"][-8:]:
        if ln.strip():
            print("  " + ln)
    report = {
        "case": "smoke_sphere3d", "mach": args.mach, "alpha": args.alpha, "threads": args.threads,
        "cfl": args.cfl, "iter_requested": args.iter, "iter_done": actual_iters,
        "points": meta["points"], "hexes": meta["hexes"], "stretch": meta["stretch"],
        "first_cell_m": meta["first_cell_m"], "rfar_m": args.rfar, "reynolds": reynolds,
        "wall_s": elapsed, "ms_per_iter": ms_per_iter, "us_per_cell_iter": us_per_cell_iter,
        "peak_working_set_mib": run["peak_working_set_mib"],
        "peak_private_mib": run["peak_private_mib"], "exit_code": run["exit_code"],
        "history_exists": bool(hist), "cd": last.get("CD"), "cl": last.get("CL"),
        "log": str(log_path), "config": str(cfg_path), "mesh": str(mesh_path),
    }
    write_json(out / f"bench_M{args.mach:g}_A{args.alpha:g}_T{args.threads}.json", report)
    if not hist and run["exit_code"] == 0:
        print("warning: history.csv not found")
    rc = run["exit_code"]
    return 0 if rc == 0 else (rc if rc > 0 else 1)


if __name__ == "__main__":
    sys.exit(main())
