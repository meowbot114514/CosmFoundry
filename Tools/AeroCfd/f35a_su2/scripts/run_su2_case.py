"""Write a SU2 config, run SU2_CFD on a generated mesh, parse results.

Usage:
  python run_su2_case.py --mesh path/to/mesh.su2 --outdir path/to/run \
      --mach 0.8 --aoa 5.39 --beta 0 --p 22638.9 --T 219.62 \
      --iters 500 --cfl 8 --threads 16 [--solver EULER] [--reynolds 0] [--restart restart.dat]
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time

SU2 = os.environ.get("SU2_CFD", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_dist\bin\SU2_CFD.exe")


def read_markers(mesh_path):
    meta = os.path.splitext(mesh_path)[0] + ".meta.txt"
    markers = []
    if os.path.exists(meta):
        for line in open(meta):
            if line.startswith("markers="):
                allm = [m for m in line.strip().split("=", 1)[1].split(",") if m]
                markers = [m for m in allm if m not in ("farfield", "symmetry")]
    return markers


def read_has_sym(mesh_path):
    meta = os.path.splitext(mesh_path)[0] + ".meta.txt"
    if os.path.exists(meta):
        for line in open(meta):
            if line.startswith("markers="):
                return "symmetry" in line.strip().split("=", 1)[1].split(",")
    return False


def write_cfg(path, mesh_name, markers, args):
    wall = ", ".join(markers)
    lines = [
        f"% SU2 case: Mach {args.mach} AoA {args.aoa} beta {args.beta}",
        f"SOLVER= {args.solver}",
        f"MACH_NUMBER= {args.mach}",
        f"AOA= {args.aoa}",
        f"SIDESLIP_ANGLE= {args.beta}",
        f"FREESTREAM_PRESSURE= {args.p}",
        f"FREESTREAM_TEMPERATURE= {args.T}",
        "REF_DIMENSIONALIZATION= DIMENSIONAL",
        "GAMMA_VALUE= 1.4",
        "GAS_CONSTANT= 287.058",
        "REF_AREA= 42.7",
        "REF_LENGTH= 4.17",
        "",
        "MARKER_FAR= ( farfield )",
        f"MARKER_EULER= ( {wall} )",
    ]
    if args.has_sym:
        lines.append("MARKER_SYM= ( symmetry )")
    if args.solver == "RANS":
        lines.append(f"MARKER_HEATFLUX= ( {wall}, 0.0 )")
    lines += [
        f"MARKER_MONITORING= ( {wall} )",
        "",
        "NUM_METHOD_GRAD= GREEN_GAUSS",
        "CFL_ADAPT= YES",
        f"CFL_ADAPT_PARAM= ( 0.5, 1.3, 1.0, {args.cfl_max} )",
        f"CFL_NUMBER= {args.cfl}",
        f"ITER= {args.iters}",
        "CONV_NUM_METHOD_FLOW= ROE",
        "MUSCL_FLOW= YES",
        "SLOPE_LIMITER_FLOW= VENKATAKRISHNAN",
        "TIME_DISCRE_FLOW= EULER_IMPLICIT",
        "LINEAR_SOLVER= FGMRES",
        "LINEAR_SOLVER_PREC= ILU",
        "LINEAR_SOLVER_ILU_FILL_IN= 0",
        "LINEAR_SOLVER_ERROR= 1e-4",
        "LINEAR_SOLVER_ITER= 10",
    ]
    if args.solver == "RANS":
        lines += [
            "KIND_TURB_MODEL= SST",
            f"REYNOLDS_NUMBER= {args.reynolds}",
            "REYNOLDS_LENGTH= 4.17",
            "VISCOSITY_MODEL= SUTHERLAND",
            "MU_REF= 1.716e-5",
            "MU_T_REF= 273.15",
            "SUTHERLAND_CONSTANT= 110.4",
        ]
    lines += [
        "",
        "MESH_FORMAT= SU2",
        f"MESH_FILENAME= {mesh_name}",
        "OUTPUT_FILES= ( RESTART, SURFACE_CSV )",
        "SCREEN_OUTPUT= ( INNER_ITER, RMS_DENSITY, RMS_MOMENTUM-X, RMS_ENERGY, LIFT, DRAG, MOMENT_Y, MOMENT_Z )",
        "SCREEN_WRT_FREQ_INNER= 25",
        "HISTORY_OUTPUT= ( ITER, RMS_RES, AERO_COEFF )",
        "WRT_FORCES_BREAKDOWN= YES",
    ]
    if args.restart:
        lines.append(f"RESTART_SOL= YES")
        lines.append(f"SOLUTION_FILENAME= {args.restart}")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def parse_history(path):
    with open(path) as f:
        lines = f.read().strip().splitlines()
    cols = [c.strip().strip('"') for c in lines[0].split(",")]
    rows = []
    for ln in lines[1:]:
        parts = [p.strip() for p in ln.split(",")]
        if len(parts) != len(cols):
            continue
        rows.append(dict(zip(cols, parts)))
    first = rows[0] if rows else {}
    last = rows[-1] if rows else {}
    out = {"rows": len(rows), "first": {k: float(v) for k, v in first.items()}, "last": {k: float(v) for k, v in last.items()}}
    # where does CL settle? take mean and std of last 10% of iterations
    n = len(rows)
    tail = rows[max(0, int(n * 0.9)):]
    if tail:
        for key in ("CL", "CD", "CMy", "CMz", "CMx", "CSF"):
            vals = [float(r[key]) for r in tail if key in r]
            out[f"{key}_avg_tail"] = sum(vals) / len(vals) if vals else 0.0
            if vals:
                out[f"{key}_spread_tail"] = max(vals) - min(vals)
    return out


def parse_forces_breakdown(path):
    """Return dict: total {CL,CD,CSF,CMx,CMy,CMz,CFx,CFy,CFz}, markers {name: {...}}."""
    text = open(path, errors="ignore").read() if os.path.exists(path) else ""
    res = {"total": {}, "markers": {}}
    m = re.search(r"Total CL:\s*([-\d.eE+]+)", text)
    for key in ("CL", "CD", "CSF", "CMx", "CMy", "CMz", "CFx", "CFy", "CFz"):
        mm = re.search(rf"Total {key}:\s*([-\d.eE+]+)", text)
        if mm:
            res["total"][key] = float(mm.group(1))
    # per surface blocks
    parts = re.split(r"Surface name:\s*", text)
    for part in parts[1:]:
        name = part.splitlines()[0].strip()
        d = {}
        for key in ("CL", "CD", "CSF", "CMx", "CMy", "CMz", "CFx", "CFy", "CFz"):
            mm = re.search(rf"Total {key}\s*\([^)]*\):\s*([-\d.eE+]+)", part)
            if mm:
                d[key] = float(mm.group(1))
        res["markers"][name] = d
    if "CL" not in res["total"] and res["markers"]:
        for i, (name, d) in enumerate(res["markers"].items()):
            pass
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mesh", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--mach", type=float, required=True)
    ap.add_argument("--aoa", type=float, default=0.0)
    ap.add_argument("--beta", type=float, default=0.0)
    ap.add_argument("--p", type=float, default=22638.9)
    ap.add_argument("--T", type=float, default=219.62)
    ap.add_argument("--iters", type=int, default=400)
    ap.add_argument("--cfl", type=float, default=8.0)
    ap.add_argument("--cfl_max", type=float, default=20.0)
    ap.add_argument("--threads", type=int, default=16)
    ap.add_argument("--solver", default="EULER")
    ap.add_argument("--reynolds", type=float, default=0.0)
    ap.add_argument("--restart", default="")
    ap.add_argument("--no-run", action="store_true")
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args()

    mesh_abs = os.path.abspath(args.mesh)
    markers = read_markers(mesh_abs)
    args.has_sym = read_has_sym(mesh_abs)
    if not markers:
        raise RuntimeError(f"no markers in {mesh_abs}.meta.txt")
    os.makedirs(args.outdir, exist_ok=True)
    outdir = os.path.abspath(args.outdir)
    mesh_copy = os.path.join(outdir, "mesh.su2")
    res_json = os.path.join(outdir, "result.json")
    if os.path.exists(res_json) and not args.force:
        print("already done:", res_json)
        return
    shutil.copyfile(mesh_abs, mesh_copy)
    for ext in (".meta.txt",):
        src = os.path.splitext(mesh_abs)[0] + ext
        if os.path.exists(src):
            shutil.copyfile(src, os.path.join(outdir, "mesh" + ext))
    # copy marker meta as mesh.meta.txt
    if not os.path.exists(os.path.join(outdir, "mesh.meta.txt")):
        # read_markers expects mesh.su2.meta.txt -> copy manually
        src_meta = os.path.splitext(mesh_abs)[0] + ".meta.txt"
        if os.path.exists(src_meta):
            shutil.copyfile(src_meta, os.path.join(outdir, "mesh.su2.meta.txt"))
    # our mesh copy is mesh.su2; ensure meta file matches mesh.su2.meta.txt
    src_meta = os.path.splitext(mesh_abs)[0] + ".meta.txt"
    if os.path.exists(src_meta):
        shutil.copyfile(src_meta, os.path.join(outdir, "mesh.meta.txt"))

    cfg = os.path.join(outdir, "case.cfg")
    write_cfg(cfg, "mesh.su2", markers, args)
    if args.no_run:
        print("wrote", cfg)
        return

    log = os.path.join(outdir, "run.log")
    t0 = time.time()
    with open(log, "w") as f:
        proc = subprocess.run([SU2, "-t", str(args.threads), "case.cfg"], cwd=outdir,
                              stdout=f, stderr=subprocess.STDOUT)
    elapsed = time.time() - t0
    out = {"args": vars(args), "exit": proc.returncode, "elapsed_s": elapsed, "markers": markers}
    hist = os.path.join(outdir, "history.csv")
    if os.path.exists(hist):
        out["history"] = parse_history(hist)
    fb = os.path.join(outdir, "forces_breakdown.dat")
    if os.path.exists(fb):
        out["forces"] = parse_forces_breakdown(fb)
    with open(res_json, "w") as f:
        json.dump(out, f, indent=1)
    print(f"done exit={proc.returncode} elapsed={elapsed:.1f}s -> {res_json}")
    if "history" in out:
        h = out["history"]
        print(f"iters={h['rows']} last CL={h['last'].get('CL')} CD={h['last'].get('CD')} CMy={h['last'].get('CMy')} "
              f"tail CL={h.get('CL_avg_tail')} CD={h.get('CD_avg_tail')} CMy={h.get('CMy_avg_tail')}")


if __name__ == "__main__":
    main()
