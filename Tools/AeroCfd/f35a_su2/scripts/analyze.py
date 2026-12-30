"""Compare SU2 CFD results with the CosmFoundry F-35A component model."""
from __future__ import annotations

import glob
import json
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import model_ref as mr
from atmo_ref import sample_air

BASE = os.environ.get("SU2_F35_CASES", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_f35\cases")

RHO_SEA = sample_air(1201.0)["density"]
A_SEA = sample_air(1201.0)["sound"]
RHO_11 = sample_air(1201.0 + 11000.0)["density"]
A_11 = sample_air(1201.0 + 11000.0)["sound"]


def cond_props(mach):
    if abs(mach - 0.3) < 1e-6:
        return RHO_SEA, A_SEA
    if abs(mach - 0.8) < 1e-6:
        return RHO_11, A_11
    raise ValueError(mach)


def load(tagdir):
    p = os.path.join(BASE, tagdir, "result.json")
    if not os.path.exists(p):
        return None
    d = json.load(open(p))
    meta = os.path.join(BASE, tagdir, "mesh.meta.txt")
    half = False
    if os.path.exists(meta):
        for line in open(meta):
            if line.startswith("half="):
                half = line.strip().endswith("1")
    d["half"] = half
    return d


def su2_forces(d, scale=None):
    if scale is None:
        scale = 2.0 if d.get("half") else 1.0
    f = d["forces"]
    total = {k: v * scale for k, v in f["total"].items()}
    markers = {n: {k: v * scale for k, v in m.items()} for n, m in f["markers"].items()}
    return total, markers


def model_at(mach, aoa, beta=0.0, omega=(0, 0, 0)):
    rho, a = cond_props(mach)
    return mr.solve_condition(mach, aoa, beta, rho, a, omega)


def model_group_force(mach, aoa, beta=0.0, names=None):
    """Model force (game body axes) summed over components in names; also per-comp dict.

    Returns (F_total_body, per_comp {name: force_body}) for the selected group."""
    comps = mr.f35_components()
    if names is not None:
        comps = [c for c in comps if c.name in names]
    rho, a = cond_props(mach)
    A = aoa * mr.D2R
    B = beta * mr.D2R
    D = np.array([-math.sin(A) * math.cos(B), math.sin(B), math.cos(A) * math.cos(B)])
    speed = mach * a
    Q = 0.5 * rho * speed * speed
    res = mr.aircraft_component_force(comps, D, np.zeros(3), Q, speed, mach)
    per = {l.name: l.force for l in res.loads}
    return res.force, per, Q


def wind_frame(aoa_deg, beta_deg):
    A = aoa_deg * mr.D2R
    B = beta_deg * mr.D2R
    Dir = np.array([-math.sin(A) * math.cos(B), math.sin(B), math.cos(A) * math.cos(B)])
    X = np.array([1.0, 0.0, 0.0])
    Y = np.array([0.0, 1.0, 0.0])
    L = X - Dir * (X @ Dir)
    L /= np.linalg.norm(L)
    S = Y - Dir * (Y @ Dir)
    S /= np.linalg.norm(S)
    return Dir, L, S


def body_to_coeff(f_body, Q, aoa_deg=0.0, beta_deg=0.0):
    """Project a game body-axis force (X up, Y right, Z nose) on the wind axes.

    Returns (CL, CY, CD): lift along projected body-up, side along projected
    body-right, drag opposite the vessel velocity (game flow Dir)."""
    Dir, L, S = wind_frame(aoa_deg, beta_deg)
    f = np.asarray(f_body, float)
    qs = Q * mr.REF_AREA
    return np.array([f @ L / qs, f @ S / qs, f @ (-Dir) / qs])


def main():
    # ---------------- 1. full aircraft M0.8 AoA=5.39 mesh convergence ----------------
    print("=== full aircraft M0.8 AoA 5.39: mesh convergence (full forces) ===")
    for tag in ["full/med_m08_a539", "full/fine_m08_a539", "full/half_m08_a539", "full/hfine_m08_a539"]:
        d = load(tag)
        if not d:
            continue
        t, _ = su2_forces(d)
        print(f"{tag:28s} half={int(d['half'])} CL={t.get('CL', 0):.4f} CD={t.get('CD', 0):.4f} "
              f"CMy={t.get('CMy', 0):.4f} CMz={t.get('CMz', 0):.4f} CFy={t.get('CFy', 0):.4f}")
    m = model_at(0.8, 5.39)
    print(f"{'model':28s} CL={m['CL']:.4f} CD={m['CD']:.4f} Cm={m['Cm']:.4f}")

    # ---------------- 2. full aircraft AoA sweeps ----------------
    print("\n=== full aircraft AoA sweep, half-fine mesh (full forces) vs model ===")
    for mach, prefix in [(0.8, "full/hfine_m08_a"), (0.3, "full/hfine_m03_a")]:
        print(f"-- M{mach} (SU2 half-fine mesh)")
        rows = []
        for a in [0.0, 2.0, 5.39, 8.0]:
            d = load(prefix + str(a))
            if not d:
                continue
            t, _ = su2_forces(d)
            mm = model_at(mach, a)
            rows.append((a, t["CL"], t["CD"], t["CMy"], mm["CL"], mm["CD"], mm["Cm"]))
            print(f"  a={a:5.2f}  CL su2={t['CL']:7.4f} model={mm['CL']:7.4f} | CD su2={t['CD']:7.4f} model={mm['CD']:7.4f} | "
                  f"CMy su2={t['CMy']:7.4f} model={mm['Cm']:7.4f}")
        if len(rows) >= 3:
            # slopes from linear fit
            A = np.array([r[0] for r in rows]) * mr.D2R
            for idx, label in [(1, "CL"), (3, "CMy")]:
                s2 = np.polyfit(A, [r[idx] for r in rows], 1)[0]
                s6 = np.polyfit(A, [r[idx + 3] for r in rows], 1)[0]
                print(f"   d{label}/dalpha su2={s2:.3f}/rad model={s6:.3f}/rad")
            # static margin: -dCm/dCL
            cl = np.array([r[1] for r in rows]); cm = np.array([r[3] for r in rows])
            clm = np.array([r[4] for r in rows]); cmm = np.array([r[6] for r in rows])
            print(f"   static margin (MAC): su2={-np.polyfit(cl, cm, 1)[0]:+.4f} model={-np.polyfit(clm, cmm, 1)[0]:+.4f}")

    # ---------------- 3. sideslip ----------------
    print("\n=== full aircraft beta=5deg (SU2 AoS=+5 => game beta=-5) ===")
    for mach, tag in [(0.8, "full/fine_m08_b5"), (0.3, "full/fine_m03_b5")]:
        d = load(tag)
        if not d:
            continue
        t, _ = su2_forces(d)
        mm = model_at(mach, 0.0, -5.0)
        print(f"M{mach}: SU2 CFy={t['CFy']:+.4f} CMz={t['CMz']:+.4f} CL={t['CL']:+.4f} CD={t['CD']:.4f} | "
              f"model CFy={mm['F'][1]/(mm['Q']*mr.REF_AREA):+.4f} CMz={mm['M'][0]/(mm['Q']*mr.REF_AREA*mr.REF_MAC):+.4f}")

    # ---------------- 4. isolated groups ----------------
    print("\n=== isolated lifting surface groups ===")
    groups = {
        "wing": ("wing", ["WingInnerR", "WingInnerL", "WingOuterR", "WingOuterL"]),
        "stab": ("stab", ["StabilatorR", "StabilatorL"]),
    }
    for grp, names in groups.values():
        for mach in (0.3, 0.8):
            print(f"-- {grp} M{mach}")
            for a in [0.0, 2.0, 4.0, 6.0]:
                tag = f"{grp}/runs/m{mach}_a{a}"
                d = load(tag)
                if not d:
                    continue
                t, mk = su2_forces(d)
                fg, per, Q = model_group_force(mach, a, 0.0, set(names))
                cmw = body_to_coeff(sum(per.values(), np.zeros(3)), Q, a, 0.0)
                print(f"  a={a:4.1f} SU2 CL={t['CL']:7.4f} CD={t['CD']:7.4f} CMy={t['CMy']:8.4f} | "
                      f"model CL={cmw[0]:7.4f} CD={cmw[2]:7.4f}")
    print("\n-- vtail sideslip (SU2 AoS=+beta => game beta=-beta)")
    for mach in (0.3, 0.8):
        print(f"-- vtail M{mach}")
        for b in [0.0, 2.0, 4.0, 8.0]:
            tag = f"vtail/runs/m{mach}_b{b}"
            d = load(tag)
            if not d:
                continue
            t, mk = su2_forces(d)
            fg, per, Q = model_group_force(mach, 0.0, -b, {"VerticalTailR", "VerticalTailL"})
            cm = body_to_coeff(fg, Q, 0.0, -b)
            # yaw moment about CG (body X) from model per-component forces at their centres
            comps = {c.name: c for c in mr.f35_components() if c.name in ("VerticalTailR", "VerticalTailL")}
            mX = 0.0
            for nm, f in per.items():
                R = np.array(comps[nm].center) - mr.CG
                mX += np.cross(R, f)[0]
            print(f"  b={b:4.1f} SU2 CFy={t['CFy']:+8.4f} CMz={t['CMz']:+8.4f} CD={t['CD']:.4f} | "
                  f"model CFy={cm[1]:+8.4f} CMz={mX/(Q*mr.REF_AREA*mr.REF_MAC):+8.4f}")

    print("\n-- fuselage group (open 0.1m gap between cockpit and centre boxes)")
    for mach in (0.3, 0.8):
        for a in (0.0, 5.39):
            tag = f"fuselage/runs/m{mach}_a{a}"
            d = load(tag)
            if not d:
                continue
            t, mk = su2_forces(d)
            print(f"M{mach} a={a:4.2f} SU2 CL={t['CL']:+.4f} CD={t['CD']:.4f} CMy={t['CMy']:+.4f} | model CL=0 CD={ (0.74*(1.0) )/42.7 * (1 + 0) :.4f} (drag area only)")

    # ---------------- 5. per-component at full aircraft M0.8 a=5.39 ----------------
    print("\n=== per-component loads, full aircraft 11 km M0.8 AoA 5.39 (half-fine SU2 vs model) ===")
    d = load("full/hfine_m08_a5.39")
    t, markers = su2_forces(d)
    mm = model_at(0.8, 5.39)
    comps = {c.name: c for c in mr.f35_components()}
    loads = {l.name: l for l in mm["loads"]}
    Dir5, Lh5, Sh5 = wind_frame(5.39, 0.0)
    QS5 = mm["Q"] * mr.REF_AREA
    pairs = [("WingInnerR", ["WingInnerR", "WingInnerL"]), ("WingOuterR", ["WingOuterR", "WingOuterL"]),
             ("StabilatorR", ["StabilatorR", "StabilatorL"]),
             ("IntakeR", ["IntakeR", "IntakeL"]), ("LERXR", ["LERXR", "LERXL"]),
             ("FuselageNose", ["FuselageNose"]), ("FuselageCockpit", ["FuselageCockpit"]),
             ("FuselageCenter", ["FuselageCenter"]), ("FuselageAft", ["FuselageAft"]),
             ("Nozzle", ["Nozzle"]), ("VerticalTailR", ["VerticalTailR", "VerticalTailL"])]
    print(f"{'component(s)':24s} {'SU2 CL':>8s} {'mod CL':>8s} {'SU2 CD':>8s} {'mod CD':>8s} {'SU2 CMy':>9s} {'mod CMy':>9s}")
    sum_su2_cl = sum_su2_cd = 0.0
    for su2name, mnames in pairs:
        m = markers.get(su2name, {})
        # model pair sums
        cl_m = cd_m = cmy_m = 0.0
        for nm in mnames:
            L = loads[nm]
            comp = comps[nm]
            f = L.force
            cl_m += (f @ Lh5) / QS5
            cd_m += (f @ (-Dir5)) / QS5
            R = np.array(comp.center) - mr.CG
            My = np.cross(R, f)[1]
            if comp.kind == "Wing":
                a2 = L.aoa_deg * mr.D2R
                My += 0.012 * (mm["Q"] * (math.cos(a2) ** 2)) * comp.area * mr.REF_MAC * (
                    1.0 + 0.5 * math.sin(a2) ** 2)
            cmy_m += My / (mm["Q"] * mr.REF_AREA * mr.REF_MAC)
        print(f"{su2name:24s} {m.get('CL', 0):8.4f} {cl_m:8.4f} {m.get('CD', 0):8.4f} {cd_m:8.4f} "
              f"{m.get('CMy', 0):9.4f} {cmy_m:9.4f}")
    print(f"TOTAL                    {t['CL']:8.4f} {mm['CL']:8.4f} {t['CD']:8.4f} {mm['CD']:8.4f} "
          f"{t['CMy']:9.4f} {mm['Cm']:9.4f}")


if __name__ == "__main__":
    main()
