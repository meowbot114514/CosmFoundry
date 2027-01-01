"""Build FA18D SU2 meshes and run the component-box validation matrix.

Usage:
  python run_batch.py [--threads 16] [--only full,wing] [--force]
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
WORK = Path(os.environ.get("SU2_FA18_WORK", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_fa18d"))
CASES = WORK / "cases"
PY = sys.executable

# Free-stream conditions from atmo_ref.sample_air(1201 + altitude) (Foundry-1).
COND = {
    0.8: dict(p=22638.90156, T=219.62029),   # 11 km
    0.3: dict(p=101311.73657, T=288.1435),   # sea level
}

MESHES = {
    "full/coarse": ["--components", "airframe", "--half", "--hwall", "0.25", "--hfar", "14",
                    "--R", "50", "--dmin", "0.35", "--dmax", "8"],
    "full/half_fine": ["--components", "airframe", "--half", "--hwall", "0.16", "--hfar", "10",
                       "--R", "60", "--dmin", "0.28", "--dmax", "7"],
    "wing": ["--components", "wing", "--hwall", "0.16", "--hfar", "9", "--R", "45",
             "--dmin", "0.25", "--dmax", "6"],
    "stab": ["--components", "stab", "--hwall", "0.14", "--hfar", "8", "--R", "40",
             "--dmin", "0.20", "--dmax", "5"],
    "vtail": ["--components", "vtail", "--hwall", "0.14", "--hfar", "8", "--R", "40",
              "--dmin", "0.20", "--dmax", "5"],
    "fuselage": ["--components", "fuselage", "--half", "--hwall", "0.16", "--hfar", "9", "--R", "45",
                 "--dmin", "0.25", "--dmax", "6"],
}

# (name, mesh, mach, aoa_deg, beta_su2_deg, iters)
CASES_LIST = []
CASES_LIST.append(("full/coarse_m08_a5.71", "full/coarse", 0.8, 5.71, 0.0, 500))
for m, tag in ((0.8, "m08"), (0.3, "m03")):
    for a in (-2.0, 0.0, 2.0, 5.71, 8.0):
        CASES_LIST.append((f"full/hfine_{tag}_a{a:g}", "full/half_fine", m, a, 0.0, 500))
for m, tag in ((0.8, "m08"), (0.3, "m03")):
    for a in (0.0, 2.0, 4.0, 6.0):
        if m == 0.3 and a == 0.0:
            continue
        CASES_LIST.append((f"wing/runs/{tag}_a{a:g}", "wing", m, a, 0.0, 500))
    for a in ((2.0, 4.0, 6.0) if m == 0.8 else (2.0, 6.0)):
        CASES_LIST.append((f"stab/runs/{tag}_a{a:g}", "stab", m, a, 0.0, 500))
    for b in (2.0, 8.0):
        CASES_LIST.append((f"vtail/runs/{tag}_b{b:g}", "vtail", m, 0.0, b, 500))
    for a in (0.0, 5.71):
        CASES_LIST.append((f"fuselage/runs/{tag}_a{a:g}", "fuselage", m, a, 0.0, 500))


def run(cmd, log_path, quiet=True):
    print(">", " ".join(str(c) for c in cmd), flush=True)
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.run([str(c) for c in cmd], stdout=log, stderr=subprocess.STDOUT)
    if proc.returncode != 0 and not quiet:
        print(Path(log_path).read_text(encoding="utf-8", errors="replace")[-2000:])
    return proc.returncode


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--threads", type=int, default=16)
    ap.add_argument("--only", default="", help="comma separated prefixes: full,wing,stab,vtail,fuselage")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--build-only", action="store_true")
    args = ap.parse_args()
    only = [s.strip() for s in args.only.split(",") if s.strip()]
    CASES.mkdir(parents=True, exist_ok=True)
    logdir = CASES / "_logs"
    logdir.mkdir(exist_ok=True)

    # 1. meshes
    for name, flags in MESHES.items():
        mesh = CASES / name / "mesh.su2"
        if mesh.exists() and not args.force:
            print("mesh exists:", mesh, flush=True)
            continue
        mesh.parent.mkdir(parents=True, exist_ok=True)
        cmd = [PY, "-X", "utf8", HERE / "build_mesh.py", "--out", mesh, "--nthreads", args.threads] + flags
        rc = run(cmd, logdir / f"mesh_{name.replace('/', '_')}.log", quiet=False)
        if rc != 0:
            print("MESH FAILED", name, "rc", rc, flush=True)
            raise SystemExit(rc)
    if args.build_only:
        return

    # 2. runs
    done = failed = skipped = 0
    for name, mesh_name, mach, aoa, beta, iters in CASES_LIST:
        if only and not any(name == p or name.startswith(p + "/") for p in only):
            continue
        run_dir = CASES / name
        res = run_dir / "result.json"
        if res.exists() and not args.force:
            skipped += 1
            print("skip existing:", name, flush=True)
            continue
        mesh = CASES / mesh_name / "mesh.su2"
        c = COND[mach]
        cmd = [PY, "-X", "utf8", HERE / "run_su2_case.py", "--mesh", mesh, "--outdir", run_dir,
               "--mach", mach, "--aoa", aoa, "--beta", beta, "--p", c["p"], "--T", c["T"],
               "--iters", iters, "--cfl", "6", "--cfl_max", "15", "--threads", args.threads]
        if args.force:
            cmd.append("--force")
        rc = run(cmd, logdir / f"su2_{name.replace('/', '_')}.log")
        if rc != 0:
            failed += 1
            print("RUN FAILED", name, "rc", rc, flush=True)
        else:
            done += 1
            # compact status
            logtxt = (logdir / f"su2_{name.replace('/', '_')}.log").read_text(encoding="utf-8", errors="replace").strip().splitlines()
            print("  ", logtxt[-2] if len(logtxt) >= 2 else "", "|", logtxt[-1] if logtxt else "", flush=True)
    print(f"batch finished: done={done} skipped={skipped} failed={failed}", flush=True)


if __name__ == "__main__":
    main()
