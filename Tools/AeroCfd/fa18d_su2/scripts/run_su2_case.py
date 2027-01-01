"""Write a SU2 config, run SU2_CFD on a generated F/A-18D mesh, parse results.

Usage:
  python run_su2_case.py --mesh path/to/mesh.su2 --outdir path/to/run \
      --mach 0.8 --aoa 5.71 --p 22638.9 --T 219.62 \
      --iters 500 --cfl 6 --cfl_max 15 --threads 16 [--force]
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import time


def find_su2(explicit: str | None = None) -> str:
    cands = []
    if explicit:
        cands.append(explicit)
    for name in ("SU2_CFD", "SU2_CFD_EXE"):
        if os.environ.get(name):
            cands.append(os.environ[name])
    if os.environ.get("SU2_HOME"):
        cands.append(os.path.join(os.environ["SU2_HOME"], "bin", "SU2_CFD.exe"))
    cands += [
        r"D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe",
        r"C:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe",
        r"E:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe",
        r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_dist\bin\SU2_CFD.exe",
    ]
    for c in cands:
        if c and os.path.exists(c):
            return c
    raise FileNotFoundError("SU2_CFD(.exe) not found; pass --su2-exe or set SU2_CFD")


def read_meta(mesh_path: str):
    base = os.path.splitext(mesh_path)[0]
    meta = {}
    for cand in (os.path.join(base, ".meta.txt"), os.path.splitext(mesh_path)[0] + ".meta.txt"):
        pass
    meta_path = base + ".meta.txt"
    if os.path.exists(meta_path):
        for line in open(meta_path, encoding="utf-8"):
            if "=" in line:
                k, v = line.strip().split("=", 1)
                meta[k] = v
    markers = [m for m in meta.get("markers", "").split(",") if m and m not in ("farfield", "symmetry")]
    return markers, meta


def write_cfg(path, mesh_name, markers, has_sym: bool, args):
    wall = ", ".join(markers)
    lines = [
        f"% SU2 case: F/A-18D component boxes, Mach {args.mach} AoA {args.aoa} AoS {args.beta}",
        f"SOLVER= {args.solver}",
        f"MACH_NUMBER= {args.mach}",
        f"AOA= {args.aoa}",
        f"SIDESLIP_ANGLE= {args.beta}",
        f"FREESTREAM_PRESSURE= {args.p}",
        f"FREESTREAM_TEMPERATURE= {args.T}",
        "REF_DIMENSIONALIZATION= DIMENSIONAL",
        "GAMMA_VALUE= 1.4",
        "GAS_CONSTANT= 287.058",
        "REF_AREA= 37.16",
        "REF_LENGTH= 3.512",
        "",
        "MARKER_FAR= ( farfield )",
        f"MARKER_EULER= ( {wall} )",
    ]
    if has_sym:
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
            "REYNOLDS_LENGTH= 3.512",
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
        "SCREEN_WRT_FREQ_INNER= 50",
        "HISTORY_OUTPUT= ( ITER, RMS_RES, AERO_COEFF )",
        "WRT_FORCES_BREAKDOWN= YES",
    ]
    if args.restart:
        lines += ["RESTART_SOL= YES", f"SOLUTION_FILENAME= {args.restart}"]
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def parse_history(path):
    with open(path) as f:
        lines = [l for l in f.read().strip().splitlines() if l.strip()]
    cols = [c.strip().strip('"') for c in lines[0].split(",")]
    rows = []
    for ln in lines[1:]:
        parts = [p.strip() for p in ln.split(",")]
        if len(parts) != len(cols):
            continue
        try:
            rows.append(dict(zip(cols, [float(x) for x in parts])))
        except ValueError:
            continue
    first = rows[0] if rows else {}
    last = rows[-1] if rows else {}
    out = {"rows": len(rows), "first": first, "last": last}
    n = len(rows)
    tail = rows[max(0, int(n * 0.9)):]
    if tail:
        for key in ("CL", "CD", "CSF", "CMx", "CMy", "CMz", "rms[Rho]"):
            vals = [r[key] for r in tail if key in r]
            if vals:
                out[f"{key}_avg_tail"] = sum(vals) / len(vals)
                out[f"{key}_spread_tail"] = max(vals) - min(vals)
    return out


def parse_forces_breakdown(path):
    res = {"total": {}, "markers": {}}
    if not os.path.exists(path):
        return res
    text = open(path, errors="ignore").read()
    keys = ("CL", "CD", "CSF", "CMx", "CMy", "CMz", "CFx", "CFy", "CFz")
    for key in keys:
        mm = re.search(rf"Total {key}:\s*([-\d.eE+]+)", text)
        if mm:
            res["total"][key] = float(mm.group(1))
    parts = re.split(r"Surface name:\s*", text)
    for part in parts[1:]:
        name = part.splitlines()[0].strip()
        d = {}
        for key in keys:
            mm = re.search(rf"Total {key}\s*\([^)]*\):\s*([-\d.eE+]+)", part)
            if mm:
                d[key] = float(mm.group(1))
        res["markers"][name] = d
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mesh", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--mach", type=float, required=True)
    ap.add_argument("--aoa", type=float, default=0.0)
    ap.add_argument("--beta", type=float, default=0.0, help="SU2 sideslip angle (deg)")
    ap.add_argument("--p", type=float, default=22638.9)
    ap.add_argument("--T", type=float, default=219.62)
    ap.add_argument("--iters", type=int, default=500)
    ap.add_argument("--cfl", type=float, default=6.0)
    ap.add_argument("--cfl_max", type=float, default=15.0)
    ap.add_argument("--threads", type=int, default=16)
    ap.add_argument("--solver", default="EULER")
    ap.add_argument("--reynolds", type=float, default=0.0)
    ap.add_argument("--restart", default="")
    ap.add_argument("--su2-exe", default=None)
    ap.add_argument("--no-run", action="store_true")
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args()

    mesh_abs = os.path.abspath(args.mesh)
    markers, meta = read_meta(mesh_abs)
    has_sym = meta.get("half", "0") == "1" or "symmetry" in meta.get("markers", "")
    if not markers:
        raise RuntimeError(f"no wall markers in {mesh_abs}.meta.txt")
    os.makedirs(args.outdir, exist_ok=True)
    outdir = os.path.abspath(args.outdir)
    res_json = os.path.join(outdir, "result.json")
    if os.path.exists(res_json) and not args.force:
        print("already done:", res_json)
        return
    mesh_copy = os.path.join(outdir, "mesh.su2")
    shutil.copyfile(mesh_abs, mesh_copy)
    meta_dst = os.path.join(outdir, "mesh.meta.txt")
    shutil.copyfile(os.path.splitext(mesh_abs)[0] + ".meta.txt", meta_dst)
    # run_su2_case expects mesh.meta.txt; read_meta uses mesh.su2 -> strip .su2
    # and look for mesh.meta.txt, so store a matching alias too.
    shutil.copyfile(meta_dst, os.path.join(outdir, "mesh.su2.meta.txt"))
    cfg = os.path.join(outdir, "case.cfg")
    write_cfg(cfg, "mesh.su2", markers, has_sym, args)
    if args.no_run:
        print("wrote", cfg)
        return
    exe = find_su2(args.su2_exe)
    log = os.path.join(outdir, "run.log")
    t0 = time.time()
    env = dict(os.environ)
    env["OMP_NUM_THREADS"] = str(args.threads)
    with open(log, "w", encoding="utf-8", errors="replace") as f:
        proc = subprocess.run([exe, "-t", str(args.threads), "case.cfg"], cwd=outdir,
                              stdout=f, stderr=subprocess.STDOUT, env=env)
    elapsed = time.time() - t0
    out = {"args": vars(args), "exit": proc.returncode, "elapsed_s": elapsed,
           "markers": markers, "meta": meta, "su2_exe": exe}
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
        print(f"iters={h['rows']} last CL={h['last'].get('CL')} CD={h['last'].get('CD')} "
              f"CMy={h['last'].get('CMy')} tail CL={h.get('CL_avg_tail')} CD={h.get('CD_avg_tail')} "
              f"CMy={h.get('CMy_avg_tail')}")
    if proc.returncode != 0:
        raise SystemExit(proc.returncode)


if __name__ == "__main__":
    main()
