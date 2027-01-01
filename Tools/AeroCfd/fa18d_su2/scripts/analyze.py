"""Compare FA18D SU2 component-box CFD results with the CFD-free game model.

Writes:
  results/analysis_report.txt
  results/su2_model_comparison.json
"""
from __future__ import annotations

import glob
import json
import math
import os
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(HERE))
import model_ref as mr
from atmo_ref import sample_air

BASE = Path(os.environ.get("SU2_FA18_CASES", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_fa18d\cases"))
RES = Path(os.environ.get("FA18D_SU2_RESULTS", str(ROOT / "Tools/AeroCfd/fa18d_su2/results")))
RES.mkdir(parents=True, exist_ok=True)

AIR = {0.8: sample_air(1201.0 + 11000.0), 0.3: sample_air(1201.0)}


def cond_props(mach):
    if abs(mach - 0.8) < 1e-6:
        return AIR[0.8]["density"], AIR[0.8]["sound"]
    if abs(mach - 0.3) < 1e-6:
        return AIR[0.3]["density"], AIR[0.3]["sound"]
    raise ValueError(mach)


def load(tag):
    p = BASE / tag / "result.json"
    if not p.exists():
        return None
    d = json.loads(p.read_text(encoding="utf-8"))
    meta = d.get("meta", {})
    d["half"] = meta.get("half", "0") == "1"
    d["nodes"] = int(meta.get("nodes", 0) or 0)
    d["tets"] = int(meta.get("tets", 0) or 0)
    return d


def su2_forces(d):
    scale = 2.0 if d.get("half") else 1.0
    f = d["forces"]
    total = {k: v * scale for k, v in f["total"].items()}
    markers = {n: {k: v * scale for k, v in m.items()} for n, m in f["markers"].items()}
    return total, markers


def wind_frame(aoa_deg, beta_deg):
    A = aoa_deg * mr.D2R
    B = beta_deg * mr.D2R
    Dir = np.array([-math.sin(A) * math.cos(B), math.sin(B), math.cos(A) * math.cos(B)])
    X = np.array([1.0, 0.0, 0.0])
    Y = np.array([0.0, 1.0, 0.0])
    L = X - Dir * (X @ Dir); L /= np.linalg.norm(L)
    S = Y - Dir * (Y @ Dir); S /= np.linalg.norm(S)
    return Dir, L, S


def body_to_coeff(f_body, Q, aoa_deg=0.0, beta_deg=0.0):
    Dir, L, S = wind_frame(aoa_deg, beta_deg)
    qs = Q * mr.REF_AREA
    f = np.asarray(f_body, float)
    return np.array([f @ L / qs, f @ S / qs, f @ (-Dir) / qs])


def model_at(mach, aoa, beta=0.0):
    rho, a = cond_props(mach)
    r = mr.solve_condition(mach, aoa, beta, rho, a)
    F, M = r["F"], r["M"]
    c = body_to_coeff(F, r["Q"], aoa, beta)
    return {
        "CL": float(c[0]), "CY": float(c[1]), "CD": float(c[2]),
        "CFy": float(F[1] / (r["Q"] * mr.REF_AREA)),
        "Cm": float(M[1] / (r["Q"] * mr.REF_AREA * mr.REF_MAC)),
        "Cmz": float(M[0] / (r["Q"] * mr.REF_AREA * mr.REF_MAC)),
        "Q": r["Q"], "F": F, "M": M, "loads": r["loads"],
    }


def model_group(mach, aoa, beta=0.0, names=None, controls=None):
    comps = mr.fa18_components()
    if names is not None:
        comps = [c for c in comps if c.name in names]
    rho, a = cond_props(mach)
    A = aoa * mr.D2R; B = beta * mr.D2R
    D = np.array([-math.sin(A) * math.cos(B), math.sin(B), math.cos(A) * math.cos(B)])
    speed = mach * a
    Q = 0.5 * rho * speed * speed
    res = mr.aircraft_component_force(comps, D, np.zeros(3), Q, speed, mach, controls)
    c = body_to_coeff(res.force, Q, aoa, beta)
    return {
        "F": res.force, "M": res.moment, "loads": {l.name: l for l in res.loads}, "Q": Q,
        "CL": float(c[0]), "CY": float(c[1]), "CD": float(c[2]),
        "CFy": float(res.force[1] / (Q * mr.REF_AREA)),
        "Cm": float(res.moment[1] / (Q * mr.REF_AREA * mr.REF_MAC)),
        "Cmz": float(res.moment[0] / (Q * mr.REF_AREA * mr.REF_MAC)),
    }


def full_sweep(tag_prefix, mach):
    rows = []
    for a in (-2.0, 0.0, 2.0, 5.71, 8.0):
        tag = f"{tag_prefix}_a{a:g}"
        d = load(tag)
        if d is None:
            print("  (missing", tag, ")")
            continue
        t, _ = su2_forces(d)
        m = model_at(mach, a)
        rows.append({
            "aoa": a, "tag": tag, "nodes": d["nodes"], "tets": d["tets"], "elapsed_s": d["elapsed_s"],
            "su2_CL": t["CL"], "su2_CD": t["CD"], "su2_CMy": t["CMy"], "su2_CMz": t["CMz"],
            "su2_CFy": t["CFy"], "su2_rms_rho": d["history"]["last"].get("rms[Rho]"),
            "model_CL": m["CL"], "model_CD": m["CD"], "model_Cm": m["Cm"],
            "model_CY": m["CY"], "model_Cmz": m["Cmz"],
        })
    return rows


def slope_stats(rows, mach, half=None):
    if len(rows) < 2:
        return {}
    A = np.array([r["aoa"] for r in rows], float) * mr.D2R
    sCL = np.polyfit(A, [r["su2_CL"] for r in rows], 1)[0]
    mCL = np.polyfit(A, [r["model_CL"] for r in rows], 1)[0]
    s_margin = -np.polyfit([r["su2_CL"] for r in rows], [r["su2_CMy"] for r in rows], 1)[0]
    m_margin = -np.polyfit([r["model_CL"] for r in rows], [r["model_Cm"] for r in rows], 1)[0]
    probe = mr.static_margin_at(mach, *cond_props(mach))
    return {"su2_dCL_da": float(sCL), "model_dCL_da": float(mCL),
            "su2_static_margin_fit": float(s_margin), "model_static_margin_fit": float(m_margin),
            "model_static_margin_probe": float(probe)}


def per_component_cruise(d, mach=0.8, aoa=5.71):
    t, markers = su2_forces(d)
    m = model_at(mach, aoa)
    loads = {l.name: l for l in m["loads"]}
    comps = {c.name: c for c in mr.fa18_components()}
    Dir, Lh, Sh = wind_frame(aoa, 0.0)
    Q = m["Q"]; QS = Q * mr.REF_AREA
    pairs = [
        ("FuselageNose", ["FuselageNose"]), ("FuselageCockpit", ["FuselageCockpit"]),
        ("FuselageCenter", ["FuselageCenter"]), ("FuselageAft", ["FuselageAft"]),
        ("NozzleR", ["NozzleR", "NozzleL"]), ("IntakeR", ["IntakeR", "IntakeL"]),
        ("LEXR", ["LEXR", "LEXL"]), ("WingInnerR", ["WingInnerR", "WingInnerL"]),
        ("WingOuterR", ["WingOuterR", "WingOuterL"]), ("FlapR", ["FlapR", "FlapL"]),
        ("AileronR", ["AileronR", "AileronL"]), ("SlatInnerR", ["SlatInnerR", "SlatInnerL"]),
        ("SlatOuterR", ["SlatOuterR", "SlatOuterL"]),
        ("StabilatorR", ["StabilatorR", "StabilatorL"]),
        ("VerticalTailR", ["VerticalTailR", "VerticalTailL"]),
        ("RudderR", ["RudderR", "RudderL"]),
    ]
    out = []
    for sn, mnames in pairs:
        sm = markers.get(sn, {})
        cl_m = cd_m = cm_m = 0.0
        for nm in mnames:
            L = loads[nm]
            comp = comps[nm]
            f = L.force
            cl_m += float(f @ Lh) / QS
            cd_m += float(f @ (-Dir)) / QS
            R = np.asarray(comp.aero_center, float) - mr.CG
            My = float(np.cross(R, f)[1])
            if comp.kind in mr.LIFTING_KINDS:
                a2 = L.aoa_deg * mr.D2R
                My += 0.012 * (Q * (math.cos(a2) ** 2)) * comp.area * mr.REF_MAC * (1.0 + 0.5 * math.sin(a2) ** 2)
            cm_m += My / (QS * mr.REF_MAC)
        out.append({
            "su2_marker": sn, "model_names": mnames,
            "label": sn if len(mnames) == 1 else (sn[:-1] + "R+L" if sn.endswith("R") else sn),
            "su2_CL": sm.get("CL", 0.0), "model_CL": cl_m,
            "su2_CD": sm.get("CD", 0.0), "model_CD": cd_m,
            "su2_CMy": sm.get("CMy", 0.0), "model_CMy": cm_m,
        })
    out.append({"su2_marker": "TOTAL", "model_names": ["TOTAL"], "label": "TOTAL",
                "su2_CL": t["CL"], "model_CL": m["CL"], "su2_CD": t["CD"], "model_CD": m["CD"],
                "su2_CMy": t["CMy"], "model_CMy": m["Cm"]})
    return out


def isolated_tables():
    res = {"wing": [], "stab": [], "vtail": [], "fuselage": []}
    # wing: model group = 4 wing panels (fixed wing); SU2 = 4 wing boxes
    for mach, tag, aa in ((0.8, "m08", (0.0, 2.0, 4.0, 6.0)), (0.3, "m03", (2.0, 4.0, 6.0))):
        for a in aa:
            d = load(f"wing/runs/{tag}_a{a:g}")
            if not d:
                continue
            t, _ = su2_forces(d)
            mg = model_group(mach, a, 0.0, set(PRESETS_NAMES["wing"]))
            res["wing"].append({"mach": mach, "aoa": a, "su2_CL": t["CL"], "su2_CD": t["CD"],
                                "su2_CMy": t["CMy"], "model_CL": mg["CL"], "model_CD": mg["CD"]})
        for a in ((2.0, 4.0, 6.0) if mach == 0.8 else (2.0, 6.0)):
            d = load(f"stab/runs/{tag}_a{a:g}")
            if not d:
                continue
            t, _ = su2_forces(d)
            mg = model_group(mach, a, 0.0, set(PRESETS_NAMES["stab"]))
            res["stab"].append({"mach": mach, "aoa": a, "su2_CL": t["CL"], "su2_CD": t["CD"],
                                "su2_CMy": t["CMy"], "model_CL": mg["CL"], "model_CD": mg["CD"],
                                "model_CMy": mg["Cm"]})
        for b in (2.0, 8.0):
            d = load(f"vtail/runs/{tag}_b{b:g}")
            if not d:
                continue
            t, _ = su2_forces(d)
            mg = model_group(mach, 0.0, -b, set(PRESETS_NAMES["vtail"]))
            res["vtail"].append({"mach": mach, "aos_su2": b, "beta_model": -b,
                                 "su2_CFy": t["CFy"], "su2_CMz": t["CMz"], "su2_CD": t["CD"],
                                 "model_CFy": mg["CFy"], "model_Cmz": mg["Cmz"], "model_CD": mg["CD"]})
        for a in (0.0, 5.71):
            d = load(f"fuselage/runs/{tag}_a{a:g}")
            if not d:
                continue
            t, _ = su2_forces(d)
            mg = model_group(mach, a, 0.0, set(PRESETS_NAMES["fuselage"]))
            res["fuselage"].append({"mach": mach, "aoa": a, "su2_CL": t["CL"], "su2_CD": t["CD"],
                                    "su2_CMy": t["CMy"], "model_CL": mg["CL"], "model_CD": mg["CD"],
                                    "model_Cm": mg["Cm"]})
    return res


PRESETS_NAMES = {
    "wing": ["WingInnerL", "WingInnerR", "WingOuterL", "WingOuterR"],
    "stab": ["StabilatorL", "StabilatorR"],
    "vtail": ["VerticalTailL", "VerticalTailR", "RudderL", "RudderR"],
    "fuselage": ["FuselageNose", "FuselageCockpit", "FuselageCenter", "FuselageAft",
                 "NozzleL", "NozzleR", "IntakeL", "IntakeR", "LEXL", "LEXR"],
}


def main():
    out_lines = []

    def P(s=""):
        out_lines.append(s)
        print(s)

    data = {}
    P("F/A-18D SU2 component-box Euler validation vs CosmFoundry distributed aero model")
    P("=" * 86)
    P(f"SU2 cases directory: {BASE}")
    P("SU2: EULER, Roe MUSCL + Venkatakrishnan, implicit, 500 iterations, CFL 6 -> 15")
    P("Half-model totals are multiplied by 2. Model mirror parses CosmFA18DAirframe.inl.")
    P("")

    # 0. convergence
    P("=== 0. Half-model mesh convergence, 11 km M0.8 AoA 5.71 (full-equivalent forces) ===")
    conv = []
    for tag in ("full/coarse_m08_a5.71", "full/hfine_m08_a5.71"):
        d = load(tag)
        if d:
            t, _ = su2_forces(d)
            m = model_at(0.8, 5.71)
            conv.append({"tag": tag, "nodes": d["nodes"], "tets": d["tets"],
                         "CL": t["CL"], "CD": t["CD"], "CMy": t["CMy"], "CFy": t["CFy"]})
            P(f"  {tag:24s} nodes={d['nodes']:5d} tets={d['tets']:6d}  CL={t['CL']:7.4f} CD={t['CD']:7.4f} "
              f"CMy={t['CMy']:+8.4f} CMz={t['CMz']:+8.4f} CFy={t['CFy']:+8.4f}")
    m = model_at(0.8, 5.71)
    P(f"  {'model (clean, no stab)':24s} {'':>17s}  CL={m['CL']:7.4f} CD={m['CD']:7.4f} Cm ={m['Cm']:+8.4f}")
    data["convergence"] = conv

    # 1. full sweeps
    data["full"] = {}
    for mach, pref, tagm in ((0.8, "full/hfine_m08", "M0.8 11 km"), (0.3, "full/hfine_m03", "M0.3 sea level")):
        P("")
        P(f"=== 1. Full aircraft AoA sweep {tagm} (half-fine x2) vs model ===")
        rows = full_sweep(pref, mach)
        P(f"  {'AoA':>6s} | {'CL su2':>8s} {'CL mod':>8s} | {'CD su2':>8s} {'CD mod':>8s} | {'CMy su2':>9s} {'Cm mod':>8s}")
        for r in rows:
            P(f"  {r['aoa']:6.2f} | {r['su2_CL']:8.4f} {r['model_CL']:8.4f} | {r['su2_CD']:8.4f} "
              f"{r['model_CD']:8.4f} | {r['su2_CMy']:+9.4f} {r['model_Cm']:+8.4f}")
        st = slope_stats(rows, mach)
        if st:
            P(f"  dCL/dalpha: SU2 {st['su2_dCL_da']:.3f}/rad vs model {st['model_dCL_da']:.3f}/rad "
              f"({100*(st['su2_dCL_da']/st['model_dCL_da']-1):+.1f}%)")
            P(f"  static margin (fit): SU2 {st['su2_static_margin_fit']:+.4f} MAC vs model fit "
              f"{st['model_static_margin_fit']:+.4f} / 1-deg probe {st['model_static_margin_probe']:+.4f} MAC")
        data["full"][str(mach)] = {"rows": rows, "stats": st}

    # 2. per-component at cruise
    P("")
    P("=== 2. Per-component loads at 11 km M0.8 AoA 5.71 (half-fine x2 vs model) ===")
    d = load("full/hfine_m08_a5.71")
    comp_rows = per_component_cruise(d, 0.8, 5.71)
    P(f"  {'component':24s} {'SU2 CL':>8s} {'mod CL':>8s} {'SU2 CD':>8s} {'mod CD':>8s} "
      f"{'SU2 CMy':>9s} {'mod CMy':>9s}")
    for r in comp_rows:
        P(f"  {r['label']:24s} {r['su2_CL']:8.4f} {r['model_CL']:8.4f} {r['su2_CD']:8.4f} "
          f"{r['model_CD']:8.4f} {r['su2_CMy']:+9.4f} {r['model_CMy']:+9.4f}")
    data["components_cruise"] = comp_rows

    # 3. isolated groups
    P("")
    P("=== 3. Isolated component groups (full mesh, SU2 vs model group) ===")
    iso = isolated_tables()
    data["isolated"] = iso
    P("-- wing (4 boxes, full mesh)")
    for r in iso["wing"]:
        P(f"  M{r['mach']:.1f} a={r['aoa']:4.1f}  SU2 CL={r['su2_CL']:7.4f} CD={r['su2_CD']:7.4f} | "
          f"model CL={r['model_CL']:7.4f} CD={r['model_CD']:7.4f}")
    for mach in (0.8, 0.3):
        rr = [r for r in iso["wing"] if r["mach"] == mach]
        if len(rr) >= 2:
            A = np.array([r["aoa"] for r in rr]) * mr.D2R
            s = np.polyfit(A, [r["su2_CL"] for r in rr], 1)[0]
            mm = np.polyfit(A, [r["model_CL"] for r in rr], 1)[0]
            P(f"     M{mach}: slope SU2 {s:.3f}/rad vs model {mm:.3f}/rad ({100*(s/mm-1):+.1f}%)")
    P("-- stabilators (2 boxes, full mesh)")
    for r in iso["stab"]:
        P(f"  M{r['mach']:.1f} a={r['aoa']:4.1f}  SU2 CL={r['su2_CL']:7.4f} CD={r['su2_CD']:7.4f} CMy={r['su2_CMy']:+8.4f} | "
          f"model CL={r['model_CL']:7.4f} CD={r['model_CD']:7.4f} CMy={r['model_CMy']:+8.4f}")
    P("-- vertical tails + rudders (4 boxes, full mesh; SU2 AoS=+b vs model beta=-b)")
    for r in iso["vtail"]:
        P(f"  M{r['mach']:.1f} AoS={r['aos_su2']:4.1f}  SU2 CFy={r['su2_CFy']:+8.4f} CMz={r['su2_CMz']:+8.4f} CD={r['su2_CD']:7.4f} | "
          f"model CFy={r['model_CFy']:+8.4f} CMz={r['model_Cmz']:+8.4f} CD={r['model_CD']:7.4f}")
    P("-- fuselage group (4 fuselage + 2 intakes + 2 LEX + 2 nozzles, half x2)")
    for r in iso["fuselage"]:
        P(f"  M{r['mach']:.1f} a={r['aoa']:4.2f}  SU2 CL={r['su2_CL']:+7.4f} CD={r['su2_CD']:7.4f} CMy={r['su2_CMy']:+8.4f} | "
          f"model CL={r['model_CL']:+7.4f} CD={r['model_CD']:7.4f} Cm={r['model_Cm']:+8.4f}")

    # 4. mesh / case overview
    P("")
    P("=== 4. Case overview ===")
    cases = []
    for rj in sorted(glob.glob(str(BASE / "**" / "result.json"), recursive=True)):
        p = Path(rj)
        rel = p.parent.relative_to(BASE).as_posix()
        d = json.loads(p.read_text(encoding="utf-8"))
        meta = d.get("meta", {})
        half = meta.get("half", "0") == "1"
        t, _ = su2_forces(d)
        h = d.get("history", {})
        args = d["args"]
        cases.append({
            "case": rel, "group": rel.split("/")[0], "name": rel.split("/")[-1],
            "half": int(half), "nodes": int(meta.get("nodes", 0) or 0),
            "tets": int(meta.get("tets", 0) or 0),
            "mach": args["mach"], "aoa_deg": args["aoa"], "beta_su2_deg": args["beta"],
            "solver": args.get("solver", "EULER"), "iters": h.get("rows", 0),
            "elapsed_s": round(d.get("elapsed_s", 0.0), 1),
            "CL": t.get("CL", ""), "CD": t.get("CD", ""), "CFy": t.get("CFy", ""),
            "CMx": t.get("CMx", ""), "CMy": t.get("CMy", ""), "CMz": t.get("CMz", ""),
            "rms_rho": h.get("last", {}).get("rms[Rho]", ""),
            "tail_CL_spread": h.get("CL_spread_tail", ""),
            "tail_CD_spread": h.get("CD_spread_tail", ""),
        })
    P(f"  completed cases: {len(cases)}")
    data["cases"] = cases

    (RES / "analysis_report.txt").write_text("\n".join(out_lines) + "\n", encoding="utf-8")
    (RES / "su2_model_comparison.json").write_text(json.dumps(data, indent=1), encoding="utf-8")
    print("wrote", RES / "analysis_report.txt")
    print("wrote", RES / "su2_model_comparison.json")


if __name__ == "__main__":
    main()
