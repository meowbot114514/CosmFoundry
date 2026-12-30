"""Run a batch of SU2 cases through run_su2_case.py (sequential)."""
import subprocess, sys, os, json, time

BASE = os.environ.get("SU2_F35_WORK", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_f35")
SCRIPTS = os.path.join(BASE, "scripts")
PY = sys.executable

# (group, tag, mach, aoa, beta, p, T, iters)
SEA = (101311.7, 288.14)
ALT11 = (22638.9, 219.62)

CASES = []
for grp, angles, machs in [
    ("wing", [0.0, 2.0, 4.0, 6.0], [0.3, 0.8]),
    ("stab", [0.0, 2.0, 4.0, 6.0], [0.3, 0.8]),
]:
    for m in machs:
        p, T = SEA if m == 0.3 else ALT11
        for a in angles:
            CASES.append((grp, f"m{m}_a{a}", m, a, 0.0, p, T, 400))

for m in (0.3, 0.8):
    p, T = SEA if m == 0.3 else ALT11
    for b in (0.0, 2.0, 4.0, 8.0):
        CASES.append(("vtail", f"m{m}_b{b}", m, 0.0, b, p, T, 400))

for m in (0.3, 0.8):
    p, T = SEA if m == 0.3 else ALT11
    for a in (0.0, 5.39):
        CASES.append(("fuselage", f"m{m}_a{a}", m, a, 0.0, p, T, 400))

only = sys.argv[1:] if len(sys.argv) > 1 else None
for grp, tag, m, aoa, beta, p, T, iters in CASES:
    name = f"{grp}_{tag}"
    if only and not any(o in name or o == grp for o in only):
        continue
    mesh = os.path.join(BASE, "cases", grp, "mesh.su2")
    outdir = os.path.join(BASE, "cases", grp, "runs", tag)
    cmd = [PY, "-u", os.path.join(SCRIPTS, "run_su2_case.py"), "--mesh", mesh, "--outdir", outdir,
           "--mach", str(m), "--aoa", str(aoa), "--beta", str(beta), "--p", str(p), "--T", str(T),
           "--iters", str(iters), "--cfl", "8", "--threads", "16"]
    t0 = time.time()
    r = subprocess.run(cmd, capture_output=True, text=True)
    last = (r.stdout.strip().splitlines() or [""])[-1]
    print(f"{name}: rc={r.returncode} {time.time()-t0:.1f}s {last}", flush=True)
