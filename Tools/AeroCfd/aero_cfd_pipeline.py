#!/usr/bin/env python3
"""Offline aerodynamic data pipeline for CosmFoundry (phase 4 of the CFD roadmap).

Two layers live here:

* ``reduced`` (always available): deterministic engineering methods implemented in
  pure Python -- modified Newtonian local-inclination pressure, normal-shock
  stagnation pressure, finite-wing horseshoe VLM -- that generate compact CSV
  response tables checked into ``Tools/AeroReferenceData/generated`` and are
  validated against closed-form/reference values.  These are *not* full CFD.
* ``su2`` (optional): a scalable case matrix + SU2 configuration generator for
  compressible RANS runs.  It only runs when ``SU2_CFD`` is installed; without a
  solver it emits configuration files and a clear message instead of inventing
  results.

Provenance/tolerances are recorded in the CSV headers and in README.md.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import os
import subprocess
import sys
from pathlib import Path

from su2_common import find_su2, freestream_reynolds

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parent.parent
REF_DATA = REPO / "Tools" / "AeroReferenceData"
OUT_DIR = REF_DATA / "generated"
SU2_DIR = ROOT / "su2"

GAMMA = 1.4
G0 = 9.80665


# --------------------------------------------------------------------------
# Modified Newtonian local-inclination pressure (NACA Report 1135, gamma=1.4)
# --------------------------------------------------------------------------
def cp_max_newtonian(mach: float, gamma: float = GAMMA) -> float:
    """Pitot (stagnation) pressure coefficient behind a normal shock.

    Cp_max = (p02 - p_inf) / q_inf.  Evaluated at M=1 for M<1; the analytic
    expression is valid for M>=1 and approaches (gamma+3)/(gamma+1)... for
    gamma=1.4 it tends to 1.8393 at M->inf (NACA 1135).
    """
    m = max(float(mach), 1.0)
    m2 = m * m
    term = ((gamma + 1.0) ** 2 * m2) / (4.0 * gamma * m2 - 2.0 * (gamma - 1.0))
    p02_pinf = (term ** (gamma / (gamma - 1.0))) * ((1.0 - gamma + 2.0 * gamma * m2) / (gamma + 1.0))
    return (2.0 / (gamma * m2)) * (p02_pinf - 1.0)


def newtonian_cylinder_crossflow_cd(mach: float, gamma: float = GAMMA) -> float:
    """Crossflow drag of an infinite circular cylinder, referenced to D*L.

    Integrating Cp = Cp_max * sin^2(theta) over the windward half of a circle
    gives F/L = q * Cp_max * R * 4/3; with reference area 2R*L this is
    Cd_cross = 2/3 * Cp_max(M).  Valid in the Newtonian (supersonic/hypersonic)
    regime; the runtime blends from empirical transonic values below M~1.8.
    """
    return (2.0 / 3.0) * cp_max_newtonian(mach, gamma)


# --------------------------------------------------------------------------
# Reduced-order horseshoe Vortex Lattice Method for flat rectangular wings
# --------------------------------------------------------------------------
def _vec_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _vec_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _vec_mul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _norm(a):
    return math.sqrt(_dot(a, a))


def _vortex_segment(point, a, b, gamma=1.0):
    """Velocity induced at ``point`` by a finite straight vortex A->B."""
    r1 = _vec_sub(point, a)
    r2 = _vec_sub(point, b)
    lvec = _vec_sub(b, a)
    cross = _cross(r1, r2)
    c2 = _dot(cross, cross)
    if c2 < 1e-14:
        return (0.0, 0.0, 0.0)
    r1n = _norm(r1)
    r2n = _norm(r2)
    if r1n < 1e-12 or r2n < 1e-12:
        return (0.0, 0.0, 0.0)
    scalar = _dot(lvec, _vec_sub(_vec_mul(r1, 1.0 / r1n), _vec_mul(r2, 1.0 / r2n)))
    return _vec_mul(cross, gamma * scalar / (4.0 * math.pi * c2))


def _solve_dense(a, b):
    """Gaussian elimination with partial pivoting for small dense systems."""
    n = len(b)
    m = [list(map(float, row)) + [float(b[i])] for i, row in enumerate(a)]
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(m[r][col]))
        if abs(m[piv][col]) < 1e-14:
            raise ValueError("singular VLM influence matrix")
        if piv != col:
            m[col], m[piv] = m[piv], m[col]
        p = m[col][col]
        for j in range(col, n + 1):
            m[col][j] /= p
        for r in range(n):
            if r == col:
                continue
            f = m[r][col]
            if f == 0.0:
                continue
            for j in range(col, n + 1):
                m[r][j] -= f * m[col][j]
    return [m[i][n] for i in range(n)]


def vlm_rectangular_cl_alpha(aspect_ratio: float, panels: int = 24) -> float:
    """Inviscid incompressible lift-curve slope of a flat rectangular wing.

    Flow is along +X, span along Y, lift +Z.  One chordwise panel, ``panels``
    equal spanwise strips, bound vortex at quarter chord, collocation at three
    quarter chord mid-span, horseshoe trailing vortices.  Returns CL_alpha per
    radian.  Used for offline calibration/cross-checks, not in the flight loop.
    """
    ar = float(aspect_ratio)
    chord = 1.0
    span = ar * chord
    n = max(4, int(panels))
    dy = span / n
    x_qc = 0.25 * chord
    x_col = 0.75 * chord
    x_far = x_col + 60.0 * chord  # ~60 chord wake cutoff (far enough for CLalpha)

    # Unknowns: one horseshoe circulation per spanwise strip.
    strips = []
    for k in range(n):
        y0 = -0.5 * span + k * dy
        y1 = y0 + dy
        a = (x_qc, y0, 0.0)
        b = (x_qc, y1, 0.0)
        a_wake = (x_far, y0, 0.0)
        b_wake = (x_far, y1, 0.0)
        col = (x_col, 0.5 * (y0 + y1), 0.0)
        strips.append((a, b, a_wake, b_wake, col))

    # Biot-Savart sign: bound vortex A->B (+Y) gives downward velocity at
    # downstream collocation when Gamma > 0?  We solve the linear system and
    # fix the sign so positive circulation yields positive lift (Kutta-Joukowski).
    influence = [[0.0] * n for _ in range(n)]
    for r in range(n):
        col_r = strips[r][4]
        for c in range(n):
            a, b, aw, bw, col = strips[c]
            v = (0.0, 0.0, 0.0)
            v = _vec_add(v, _vortex_segment(col_r, a, b, 1.0))        # bound
            v = _vec_add(v, _vortex_segment(col_r, aw, a, 1.0))       # left trailing (into wake)
            v = _vec_add(v, _vortex_segment(col_r, b, bw, 1.0))       # right trailing (to wake)
            influence[r][c] = v[2]
    # Boundary condition: w_ind + V_inf_z = 0.  For alpha=1 rad small-angle
    # V_inf = (1, 0, -alpha) >=> w_ind = +alpha if lift normal is +z?  We
    # compute both and select the sign that gives positive lift in Kutta-Joukowski
    # (L = rho * V * Gamma * span, positive lifting circulation).
    alpha = 1.0
    rhs = [-alpha] * n
    circ = _solve_dense(influence, rhs)
    # Total bound circulation distribution: CL = 2 * sum(Gamma*dy) / (V * S)
    # (symmetric loading sum; S = chord * span, V=1).
    total_circulation = sum(circ) * dy
    cl = 2.0 * total_circulation / (chord * span)
    # Our Biot-Savart orientation may yield negative for positive alpha depending
    # on vortex direction; the lift slope magnitude is invariant and the sign is
    # fixed here for the flat wing lifting convention.
    return abs(cl)


def lifting_line_cl_alpha(aspect_ratio: float) -> float:
    """Prandtl finite-wing approximation 2*pi*AR/(AR+2) (per rad)."""
    return 2.0 * math.pi * aspect_ratio / (aspect_ratio + 2.0)


def helmbold_cl_alpha(aspect_ratio: float) -> float:
    """Helmbold low-AR finite-wing approximation 2*pi*AR/(2+sqrt(4+AR^2))."""
    return 2.0 * math.pi * aspect_ratio / (2.0 + math.sqrt(4.0 + aspect_ratio * aspect_ratio))


# --------------------------------------------------------------------------
# Table generation
# --------------------------------------------------------------------------
def write_csv(path: Path, header, rows):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(header)
        w.writerows(rows)


def generate(out_dir: Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)

    machs = [1.0, 1.1, 1.17, 1.2, 1.3, 1.4, 1.5, 1.6, 1.8, 2.0, 2.5, 3.0, 4.0, 5.0,
             6.0, 8.0, 10.0, 12.0, 15.0, 20.0]
    rows = []
    for m in machs:
        cp = cp_max_newtonian(m)
        rows.append([f"{m:.2f}", f"{cp:.6f}", f"{newtonian_cylinder_crossflow_cd(m):.6f}"])
    write_csv(
        out_dir / "cylinder_crossflow_modnewtonian.csv",
        ["mach", "cp_max", "cd_cross_newtonian"],
        rows,
    )

    # Flat normal plate: Cp = Cp_max on the windward face (Newtonian).
    write_csv(
        out_dir / "flat_plate_normal_modnewtonian.csv",
        ["mach", "cd_normal_plate"],
        [[f"{m:.2f}", f"{cp_max_newtonian(m):.6f}"] for m in machs],
    )

    # VLM finite-wing lift slope vs analytical lifting line.
    vlm_rows = []
    for ar in [1.0, 1.5, 2.0, 2.3094010768, 3.0, 4.0, 6.0]:
        vlm = vlm_rectangular_cl_alpha(ar)
        ll = lifting_line_cl_alpha(ar)
        helm = helmbold_cl_alpha(ar)
        vlm_rows.append([f"{ar:.4f}", f"{vlm:.5f}", f"{helm:.5f}", f"{ll:.5f}",
                         f"{(vlm / helm - 1.0) * 100.0:+.2f}"])
    write_csv(
        out_dir / "wing_vlm_cl_alpha_incompressible.csv",
        ["aspect_ratio", "vlm_cl_alpha_per_rad", "helmbold_cl_alpha_per_rad",
         "prandtl_ll_cl_alpha_per_rad", "vlm_vs_helmbold_percent"],
        vlm_rows,
    )

    meta = {
        "generator": "Tools/AeroCfd/aero_cfd_pipeline.py",
        "method": "modified Newtonian local-inclination pressure (gamma=1.4) + horseshoe VLM",
        "kind": "reduced-order offline engineering data, NOT full RANS/LES CFD",
        "gamma": GAMMA,
        "files": [
            "cylinder_crossflow_modnewtonian.csv",
            "flat_plate_normal_modnewtonian.csv",
            "wing_vlm_cl_alpha_incompressible.csv",
        ],
        "tolerances": {
            "cp_max_analytic": "closed form NACA 1135; double precision",
            "vlm_vs_lifting_line": "finite-wing method comparison, not experimental validation",
        },
    }
    (out_dir / "provenance.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    print(f"generated {len(rows)} Mach rows and {len(vlm_rows)} VLM rows in {out_dir}")


# --------------------------------------------------------------------------
# Validation
# --------------------------------------------------------------------------
def validate(out_dir: Path) -> bool:
    ok = True

    def check(name, cond, detail=""):
        nonlocal ok
        status = "PASS" if cond else "FAIL"
        print(f"[{status}] {name}" + (f"  ({detail})" if detail else ""))
        if not cond:
            ok = False

    # Newtonian physics limits / NACA 1135 spot values.
    cp5 = cp_max_newtonian(5.0)
    cp100 = cp_max_newtonian(100.0)
    cp1 = cp_max_newtonian(1.0)
    check("Cp_max M5 ~ 1.8088 (NACA 1135 gamma=1.4)", abs(cp5 - 1.8088) < 0.003, f"{cp5:.4f}")
    check("Cp_max M100 -> 1.8393", abs(cp100 - 1.8393) < 0.001, f"{cp100:.4f}")
    check("Cp_max M1 ~ 1.2756", abs(cp1 - 1.2756) < 0.002, f"{cp1:.4f}")
    check("cylinder crossflow limit 2/3*1.8393 = 1.2262", abs(newtonian_cylinder_crossflow_cd(100.0) - 1.2262) < 0.001)

    # Generated CSV checks.
    path = out_dir / "cylinder_crossflow_modnewtonian.csv"
    if not path.exists():
        check("cylinder CSV exists", False, str(path))
    else:
        with path.open(encoding="utf-8") as f:
            r = list(csv.DictReader(f))
        check("cylinder CSV has 20 Mach rows", len(r) == 20, str(len(r)))
        check("crossflow Cd increases with Mach (M1..M20)",
              float(r[0]["cd_cross_newtonian"]) < float(r[-1]["cd_cross_newtonian"]))
        # spot-check table against analytic formula
        err = max(abs(float(row["cd_cross_newtonian"]) - newtonian_cylinder_crossflow_cd(float(row["mach"])))
                  for row in r)
        check("cylinder CSV matches formula (<1e-6)", err < 1e-6, f"max err {err:.2e}")

    vpath = out_dir / "wing_vlm_cl_alpha_incompressible.csv"
    if not vpath.exists():
        check("VLM CSV exists", False, str(vpath))
    else:
        with vpath.open(encoding="utf-8") as f:
            vr = list(csv.DictReader(f))
        check("VLM CSV has 7 aspect ratios", len(vr) == 7, str(len(vr)))
        max_dev = max(abs(float(row["vlm_vs_helmbold_percent"])) for row in vr)
        check("VLM CL_alpha close to Helmbold finite-wing estimate (<8%)", max_dev < 8.0, f"max dev {max_dev:.2f}%")
        check("VLM CL_alpha increases with AR",
              float(vr[0]["vlm_cl_alpha_per_rad"]) < float(vr[-1]["vlm_cl_alpha_per_rad"]))

    # Existing wind-tunnel reference files that the offline pipeline is meant
    # to cross-check (read-only integrity checks: headers + row counts).
    def read_ref_rows(path: Path):
        lines = []
        header = None
        with path.open(encoding="utf-8") as f:
            for raw in f:
                s = raw.strip()
                if not s or s.startswith("#"):
                    continue
                if header is None:
                    header = s.lstrip("\ufeff").split(",")
                    continue
                vals = s.split(",")
                if len(vals) >= len(header):
                    lines.append(dict(zip(header, vals)))
        return header or [], lines

    refs = {
        "hb2_transonic_2025.csv": (32, "CA0"),
        "agardb_transonic_2020.csv": (146, "coefficient"),
        "apollo_cm_cd_shield_forward_tn_d3890.csv": (12, "cd"),
        "cone_foredrag_tn_d3088_fig13.csv": (22, "cd_10"),
        "sphere_highre_0.3_6.csv": (32, "mach"),
    }
    for name, (nrows, col) in refs.items():
        p = REF_DATA / name
        if not p.exists():
            check(f"reference {name} exists", False, str(p))
            continue
        header, rows = read_ref_rows(p)
        has_col = col in header
        check(f"reference {name}: {nrows} rows, column {col}", len(rows) == nrows and has_col,
              f"rows={len(rows)} col={has_col}")

    # SU2 case matrix presence.
    matrix = SU2_DIR / "cases.json"
    if matrix.exists():
        data = json.loads(matrix.read_text(encoding="utf-8"))
        cases = data.get("cases", [])
        check("SU2 case matrix has >= 8 canonical cases", len(cases) >= 8, str(len(cases)))
    else:
        check("SU2 case matrix exists", False, str(matrix))

    # Compact CFD visualization datasets consumed by Aero Lab / Aero Monitor.
    cfd_files = sorted((REF_DATA / "cfd").glob("*.cfd.json"))
    check("CFD view datasets >= 2", len(cfd_files) >= 2, str(len(cfd_files)))
    cfd_ok = bool(cfd_files)
    details = []
    for p in cfd_files:
        d = json.loads(p.read_text(encoding="utf-8"))
        field = d.get("field", {})
        ok_ds = (d.get("format") == "cosmfoundry.cfd.view.v1"
                 and len(d.get("surface", [])) >= 64
                 and len(d.get("contours", [])) >= 3
                 and field.get("nx", 0) * field.get("ny", 0) == len(field.get("mach", []))
                 and len(field.get("cp", [])) == len(field.get("mach", []))
                 and "mach" in d and "final_cd" in d)
        cfd_ok = cfd_ok and ok_ds
        details.append(f"{d.get('case')} M{d.get('mach')} {len(d.get('surface', []))}pts")
    check("CFD view datasets schema/surface/field", cfd_ok, "; ".join(details))

    print("VALIDATION", "PASSED" if ok else "FAILED")
    return ok


# --------------------------------------------------------------------------
# SU2 optional runner
# --------------------------------------------------------------------------
def su2_write_configs(out: Path) -> int:
    matrix = SU2_DIR / "cases.json"
    if not matrix.exists():
        print(f"missing {matrix}")
        return 2
    data = json.loads(matrix.read_text(encoding="utf-8"))
    out.mkdir(parents=True, exist_ok=True)
    count = 0
    for case in data["cases"]:
        wall_markers = case.get("wall_markers", ["wall"])
        far_markers = case.get("far_markers", ["farfield"])
        heatflux = ", ".join(f"{m}, 0.0" for m in wall_markers)
        far = " ".join(far_markers)
        plotting = ", ".join(wall_markers)
        monitoring = wall_markers[0]
        for mach in case.get("mach", []):
            for alpha in case.get("alpha_deg", [0.0]):
                name = f"{case['name']}_M{mach:g}_A{alpha:g}".replace(".", "p").replace("-", "m")
                cfg = out / f"{name}.cfg"
                ref_length = case.get("ref_length_m", 1.0)
                reynolds = freestream_reynolds(mach, ref_length_m=ref_length)
                lines = [
                    "% auto-generated by Tools/AeroCfd/aero_cfd_pipeline.py",
                    f"% case: {case['name']} -- {case.get('description', '')}",
                    f"% mesh: mesh_{case['name']}.su2 must exist with markers: "
                    f"wall={', '.join(wall_markers)}, farfield={', '.join(far_markers)}",
                    "% NOTE: template only. Verify 2D/axisymmetric/symmetry switches and mesh",
                    "% topology (see cases.json); generated smoke scripts are separate benchmarks.",
                    "SOLVER= RANS",
                    f"KIND_TURB_MODEL= {case.get('turbulence', 'SST')}",
                    f"MACH_NUMBER= {mach}",
                    f"AOA= {alpha}",
                    "SIDESLIP_ANGLE= 0.0",
                    "FREESTREAM_PRESSURE= 101325.0",
                    "FREESTREAM_TEMPERATURE= 288.15",
                    "REF_DIMENSIONALIZATION= DIMENSIONAL",
                    f"REF_AREA= {case.get('ref_area_m2', 1.0)}",
                    f"REF_LENGTH= {ref_length}",
                    f"REYNOLDS_NUMBER= {reynolds:.6g}",
                    f"REYNOLDS_LENGTH= {ref_length}",
                    "VISCOSITY_MODEL= SUTHERLAND",
                    "MU_REF= 1.716e-5",
                    "MU_T_REF= 273.15",
                    "SUTHERLAND_CONSTANT= 110.4",
                    f"MARKER_FAR= ( {far} )",
                    f"MARKER_HEATFLUX= ( {heatflux} )",
                    f"MARKER_PLOTTING= ( {plotting} )",
                    f"MARKER_MONITORING= ( {monitoring} )",
                    "NUM_METHOD_GRAD= GREEN_GAUSS",
                    "CFL_NUMBER= 3.0",
                    "CFL_ADAPT= NO",
                    "ITER= 3000",
                    "CONV_NUM_METHOD_FLOW= ROE",
                    "MUSCL_FLOW= YES",
                    "SLOPE_LIMITER_FLOW= VENKATAKRISHNAN",
                    "TIME_DISCRE_FLOW= EULER_IMPLICIT",
                    "LINEAR_SOLVER= FGMRES",
                    "LINEAR_SOLVER_PREC= ILU",
                    "LINEAR_SOLVER_ILU_FILL_IN= 0",
                    "LINEAR_SOLVER_ERROR= 1e-4",
                    "LINEAR_SOLVER_ITER= 10",
                    "MESH_FORMAT= SU2",
                    f"MESH_FILENAME= mesh_{case['name']}.su2",
                    "OUTPUT_FILES= (RESTART, PARAVIEW, SURFACE_PARAVIEW)",
                ]
                cfg.write_text("\n".join(lines) + "\n", encoding="utf-8")
                count += 1
    print(f"wrote {count} SU2 config templates to {out}")
    return 0


def su2_run(cfg_dir: Path, su2_exe: str | None = None, threads: int = 8) -> int:
    exe = find_su2(su2_exe)
    if not exe:
        print("SU2_CFD not found (checked --su2-exe, SU2_CFD_EXE, SU2_HOME, PATH, local SU2* dirs).")
        print("Provide body-fitted meshes named in Tools/AeroCfd/su2/cases.json; no CFD results are fabricated.")
        return 3
    cfgs = sorted(cfg_dir.glob("*.cfg"))
    if not cfgs:
        print(f"no .cfg files in {cfg_dir}; run `su2 --generate-configs` first")
        return 2
    missing = []
    for cfg in cfgs:
        mesh_name = None
        for line in cfg.read_text(encoding="utf-8", errors="replace").splitlines():
            stripped = line.strip()
            if stripped.startswith("MESH_FILENAME") and "=" in stripped:
                mesh_name = stripped.split("=", 1)[1].strip()
        if mesh_name and not (cfg_dir / mesh_name).exists():
            missing.append(mesh_name)
    if missing:
        unique = sorted(set(missing))
        print(f"{len(missing)} of {len(cfgs)} configs reference missing mesh files ({len(unique)} unique):")
        for name in unique[:12]:
            print(f"  missing {name}")
        if len(unique) > 12:
            print(f"  ... and {len(unique) - 12} more")
        print("Generate the body-fitted meshes described in Tools/AeroCfd/su2/cases.json first; "
              "use smoke_cylinder2d.py / smoke_sphere3d.py for runnable smoke benchmarks. No CFD results are fabricated.")
        return 4
    env = os.environ.copy()
    env["OMP_NUM_THREADS"] = str(threads)
    print(f"using {exe} with -t {threads} (OMP_NUM_THREADS={threads})")
    for cfg in cfgs:
        print(f"running SU2_CFD {cfg}")
        r = subprocess.run([exe, "-t", str(threads), str(cfg)], cwd=str(cfg_dir), env=env)
        if r.returncode != 0:
            return r.returncode
    return 0


# --------------------------------------------------------------------------
def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("generate", help="generate reduced-order CSV tables")
    g.add_argument("--out", default=str(OUT_DIR))
    v = sub.add_parser("validate", help="validate generated tables and reference inputs")
    v.add_argument("--out", default=str(OUT_DIR))
    s = sub.add_parser("su2", help="SU2 case configuration/run helper")
    s.add_argument("--generate-configs", action="store_true")
    s.add_argument("--out", default=str(SU2_DIR / "generated"))
    s.add_argument("--run", action="store_true")
    s.add_argument("--su2-exe", default=None, help="path to SU2_CFD(.exe); default auto-discovers")
    s.add_argument("--threads", type=int, default=8, help="OpenMP threads passed via -t / OMP_NUM_THREADS")
    args = ap.parse_args(argv)

    if args.cmd == "generate":
        generate(Path(args.out))
        return 0
    if args.cmd == "validate":
        return 0 if validate(Path(args.out)) else 1
    if args.cmd == "su2":
        out = Path(args.out)
        if args.generate_configs:
            rc = su2_write_configs(out)
            if rc != 0 or not args.run:
                return rc
        if args.run:
            return su2_run(out, su2_exe=args.su2_exe, threads=args.threads)
        print("nothing to do; pass --generate-configs and/or --run")
        return 0
    return 2


if __name__ == "__main__":
    sys.exit(main())
