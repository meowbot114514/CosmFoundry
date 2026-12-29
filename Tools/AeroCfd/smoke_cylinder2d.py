#!/usr/bin/env python3
"""Minimal SU2 smoke/benchmark case: 2D planar flow around a circular cylinder.

Generates a body-fitted O-grid quad mesh (SU2 .su2), writes a SU2 v8.x RANS
(SST) configuration, runs SU2_CFD with a bounded OpenMP thread count and
reports wall time, peak working set, per-iteration cost and final CD/CL.
This is a smoke/benchmark case, not a validated production dataset.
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


def write_cylinder_mesh(path: Path, radius=0.5, rfar=15.0, ncirc=64, nrad=64, first_cell=2.0e-5):
    """Structured O-grid around a cylinder; quad connectivity is CCW."""
    path.parent.mkdir(parents=True, exist_ok=True)
    stretch = solve_stretch(nrad, radius, rfar, first_cell)
    radii = []
    for j in range(nrad + 1):
        f = math.expm1(stretch * j / nrad) / math.expm1(stretch)
        radii.append(radius + (rfar - radius) * f)
    points = []
    for j in range(nrad + 1):
        r = radii[j]
        for i in range(ncirc):
            theta = 2.0 * math.pi * i / ncirc
            points.append((r * math.cos(theta), r * math.sin(theta)))

    def nid(j, i):
        return j * ncirc + (i % ncirc)

    elems = []
    for j in range(nrad):
        for i in range(ncirc):
            # CCW: inner_i -> outer_i -> outer_i+1 -> inner_i+1
            elems.append((nid(j, i), nid(j + 1, i), nid(j + 1, i + 1), nid(j, i + 1)))

    lines = ["NDIME= 2\n", f"NELEM= {len(elems)}\n"]
    for k, (a, b, c, d) in enumerate(elems):
        lines.append(f"9 {a} {b} {c} {d} {k}\n")
    lines.append(f"NPOIN= {len(points)}\n")
    for idx, (x, y) in enumerate(points):
        lines.append(f"{x:.12e} {y:.12e} {idx}\n")
    lines.append("NMARK= 2\n")
    lines.append("MARKER_TAG= cylinder\n")
    lines.append(f"MARKER_ELEMS= {ncirc}\n")
    for i in range(ncirc):
        lines.append(f"3 {nid(0, i)} {nid(0, i + 1)}\n")
    lines.append("MARKER_TAG= farfield\n")
    lines.append(f"MARKER_ELEMS= {ncirc}\n")
    for i in range(ncirc):
        lines.append(f"3 {nid(nrad, i)} {nid(nrad, i + 1)}\n")
    path.write_text("".join(lines), encoding="ascii")
    return {
        "points": len(points),
        "quads": len(elems),
        "stretch": stretch,
        "first_cell_m": radii[1] - radii[0],
        "far_radius_m": rfar,
        "radius_m": radius,
    }


def write_config(path: Path, mesh_name: str, mach: float, alpha: float, iters: int,
                 reynolds: float, ref_length: float, cfl: float, scheme: str = "ROE",
                 paraview: bool = False, screen_every: int = 10):
    outputs = "RESTART, SURFACE_CSV, PARAVIEW_ASCII" if paraview else "RESTART, SURFACE_CSV"
    extra = ""
    if paraview:
        extra = ("VOLUME_OUTPUT= ( COORDINATES, SOLUTION, PRIMITIVE )\n"
                 "WRT_RESTART_OVERWRITE= YES\n"
                 "WRT_SURFACE_OVERWRITE= YES\n")
    cfg = f"""% SU2 v8.x smoke/benchmark: 2D planar cylinder, compressible RANS SST
SOLVER= RANS
KIND_TURB_MODEL= SST
MACH_NUMBER= {mach:g}
AOA= {alpha:g}
SIDESLIP_ANGLE= 0.0
FREESTREAM_PRESSURE= {DEFAULT_PRESSURE_PA}
FREESTREAM_TEMPERATURE= {DEFAULT_TEMPERATURE_K}
REF_DIMENSIONALIZATION= DIMENSIONAL
REF_AREA= {ref_length:g}
REF_LENGTH= {ref_length:g}
REYNOLDS_NUMBER= {reynolds:.6g}
REYNOLDS_LENGTH= {ref_length:g}
VISCOSITY_MODEL= SUTHERLAND
MU_REF= 1.716e-5
MU_T_REF= 273.15
SUTHERLAND_CONSTANT= 110.4

MARKER_FAR= ( farfield )
MARKER_HEATFLUX= ( cylinder, 0.0 )
MARKER_PLOTTING= ( cylinder )
MARKER_MONITORING= ( cylinder )

NUM_METHOD_GRAD= GREEN_GAUSS
CFL_NUMBER= {cfl:g}
CFL_ADAPT= NO
ITER= {iters}
CONV_NUM_METHOD_FLOW= {scheme}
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
{extra}OUTPUT_FILES= ( {outputs} )
SCREEN_OUTPUT= ( INNER_ITER, RMS_DENSITY, RMS_MOMENTUM-X, RMS_MOMENTUM-Y, RMS_ENERGY, DRAG, LIFT )
SCREEN_WRT_FREQ_INNER= {screen_every}
HISTORY_OUTPUT= ( ITER, RMS_RES, AERO_COEFF )
"""
    path.write_text(cfg, encoding="utf-8")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", default=str(ROOT.parent.parent / "Saved" / "TestReports" / "AeroCfd" / "smoke_cylinder2d"))
    ap.add_argument("--mach", type=float, default=0.3)
    ap.add_argument("--alpha", type=float, default=0.0)
    ap.add_argument("--iter", type=int, default=100)
    ap.add_argument("--cfl", type=float, default=5.0)
    ap.add_argument("--scheme", default="ROE", choices=["ROE", "AUSM", "SLAU2"])
    ap.add_argument("--write-paraview", action="store_true",
                    help="also write PARAVIEW_ASCII volume/surface files with primitive fields")
    ap.add_argument("--threads", type=int, default=8)
    ap.add_argument("--ncirc", type=int, default=64)
    ap.add_argument("--nrad", type=int, default=64)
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
    mesh_path = out / "cylinder2d.su2"
    cfg_path = out / f"cylinder2d_M{args.mach:g}_A{args.alpha:g}.cfg"
    meta = write_cylinder_mesh(mesh_path, radius=args.radius, rfar=args.rfar,
                               ncirc=args.ncirc, nrad=args.nrad, first_cell=args.first_cell)
    diameter = 2.0 * args.radius
    reynolds = args.reynolds if args.reynolds else freestream_reynolds(args.mach, ref_length_m=diameter)
    write_config(cfg_path, mesh_path.name, args.mach, args.alpha, args.iter, reynolds, diameter, args.cfl,
                 scheme=args.scheme, paraview=args.write_paraview)
    print(f"mesh: {meta['points']} points, {meta['quads']} quads, first cell {meta['first_cell_m']:.6g} m, "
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
    last = hist["last"] if hist else {}
    print(f"exit={run['exit_code']} wall={elapsed:.3f} s peak_ws={run['peak_working_set_mib']:.1f} MiB "
          f"peak_private={run['peak_private_mib']:.1f} MiB threads={args.threads} "
          f"iter_req={args.iter} iter_done={actual_iters} ms_per_iter={ms_per_iter or 0:.3f}")
    for ln in run["tail"][-8:]:
        if ln.strip():
            print("  " + ln)
    report = {
        "case": "smoke_cylinder2d", "mach": args.mach, "alpha": args.alpha, "threads": args.threads,
        "cfl": args.cfl, "iter_requested": args.iter, "iter_done": actual_iters,
        "points": meta["points"], "quads": meta["quads"], "stretch": meta["stretch"],
        "first_cell_m": meta["first_cell_m"], "rfar_m": args.rfar, "reynolds": reynolds,
        "wall_s": elapsed, "ms_per_iter": ms_per_iter,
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
