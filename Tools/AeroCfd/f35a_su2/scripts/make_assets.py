"""Build summary CSV, comparison tables and PNG figures for the F-35A SU2 validation."""
from __future__ import annotations

import csv
import glob
import json
import math
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import model_ref as mr
from analyze import (BASE, load, su2_forces, model_at, model_group_force, body_to_coeff, cond_props)
from atmo_ref import sample_air

OUT = os.environ.get("SU2_F35_ASSETS", os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets")))
os.makedirs(OUT, exist_ok=True)


def collect_summary():
    rows = []
    for rj in sorted(glob.glob(os.path.join(BASE, "**", "result.json"), recursive=True)):
        d = json.load(open(rj))
        run_dir = os.path.dirname(rj)
        rel = os.path.relpath(run_dir, BASE).replace("\\", "/")
        parts = rel.split("/")
        group = parts[0]
        name = parts[-1]
        meta = {}
        metaf = os.path.join(run_dir, "mesh.meta.txt")
        if os.path.exists(metaf):
            for line in open(metaf):
                if "=" in line:
                    k, v = line.strip().split("=", 1)
                    meta[k] = v
        # nodes/tets from meta may not be in run dir copy; use mesh.su2 or original logs
        h = d.get("history", {})
        t = d.get("forces", {}).get("total", {})
        args = d["args"]
        rows.append({
            "case": rel, "group": group, "name": name,
            "half": meta.get("half", "0"),
            "mach": args["mach"], "aoa_deg": args["aoa"], "beta_su2_deg": args["beta"],
            "solver": args.get("solver", "EULER"), "iters": h.get("rows", 0),
            "elapsed_s": round(d.get("elapsed_s", 0), 1),
            "CL": t.get("CL", ""), "CD": t.get("CD", ""), "CFy": t.get("CSF", ""),
            "CMx": t.get("CMx", ""), "CMy": t.get("CMy", ""), "CMz": t.get("CMz", ""),
            "rms_rho": h.get("last", {}).get("rms[Rho]", ""),
            "rms_rhoE": h.get("last", {}).get("rms[RhoE]", ""),
        })
    csvp = os.path.join(OUT, "su2_f35a_cases.csv")
    with open(csvp, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print("wrote", csvp, len(rows), "cases")
    return rows


def model_curve(mach, alphas, betas=None):
    cls, cds, cms = [], [], []
    for a in alphas:
        r = model_at(mach, a)
        cls.append(r["CL"]); cds.append(r["CD"]); cms.append(r["Cm"])
    return np.array(cls), np.array(cds), np.array(cms)


def fig_full_sweeps():
    alphas = np.linspace(0, 8.5, 35)
    fig, axes = plt.subplots(1, 3, figsize=(15, 4.4))
    for mach, prefix, color in [(0.8, "full/hfine_m08_a", "#1f77b4"), (0.3, "full/hfine_m03_a", "#d62728")]:
        a_su2, cl_su2, cd_su2, cm_su2 = [], [], [], []
        tags = {"0.0": "0.0", "2.0": "2.0", "5.39": "5.39", "8.0": "8.0"}
        for k, tag in tags.items():
            d = load(prefix + tag)
            if not d:
                continue
            t, _ = su2_forces(d)
            a_su2.append(float(k)); cl_su2.append(t["CL"]); cd_su2.append(t["CD"]); cm_su2.append(t["CMy"])
        cl_m, cd_m, cm_m = model_curve(mach, alphas)
        lbl = f"M{mach}"
        axes[0].plot(alphas, cl_m, "-", color=color, label=f"model {lbl}")
        axes[0].plot(a_su2, cl_su2, "o", color=color, label=f"SU2 {lbl}")
        axes[1].plot(cl_m, cd_m, "-", color=color, label=f"model {lbl}")
        axes[1].plot(cl_su2, cd_su2, "o", color=color, label=f"SU2 {lbl}")
        axes[2].plot(cl_m, cm_m, "-", color=color, label=f"model {lbl}")
        axes[2].plot(cl_su2, cm_su2, "o", color=color, label=f"SU2 {lbl}")
    axes[0].set_xlabel("AoA (deg)"); axes[0].set_ylabel("CL"); axes[0].set_title("Full aircraft lift curve")
    axes[1].set_xlabel("CL"); axes[1].set_ylabel("CD (log)"); axes[1].set_yscale("log"); axes[1].set_title("Drag polar (Euler vs model incl. Cd0)")
    axes[2].set_xlabel("CL"); axes[2].set_ylabel("Cm (pitch, +nose-up)"); axes[2].set_title("Pitching moment (static margin)")
    for ax in axes:
        ax.grid(True, alpha=0.3); ax.legend(fontsize=8)
        ax.axhline(0, color="k", lw=0.5)
    fig.tight_layout()
    p = os.path.join(OUT, "F35A_SU2_full_sweeps.png")
    fig.savefig(p, dpi=150)
    plt.close(fig)
    print("wrote", p)


def fig_components():
    d = load("full/hfine_m08_a5.39")
    t, markers = su2_forces(d)
    mm = model_at(0.8, 5.39)
    comps = {c.name: c for c in mr.f35_components()}
    loads = {l.name: l for l in mm["loads"]}
    QS = mm["Q"] * mr.REF_AREA
    Dir, Lh, Sh = mr.__dict__.get("_dummy", (None, None, None))
    A = 5.39 * mr.D2R
    Dir = np.array([-math.sin(A), 0.0, math.cos(A)])
    Lh = np.array([math.cos(A), 0.0, math.sin(A)])
    pairs = [("WingInnerR", ["WingInnerR", "WingInnerL"]), ("WingOuterR", ["WingOuterR", "WingOuterL"]),
             ("StabilatorR", ["StabilatorR", "StabilatorL"]),
             ("IntakeR", ["IntakeR", "IntakeL"]), ("LERXR", ["LERXR", "LERXL"]),
             ("FuselageNose", ["FuselageNose"]), ("FuselageCockpit", ["FuselageCockpit"]),
             ("FuselageCenter", ["FuselageCenter"]), ("FuselageAft", ["FuselageAft"]),
             ("Nozzle", ["Nozzle"]), ("VerticalTailR", ["VerticalTailR", "VerticalTailL"])]
    labels, su2_cl, mod_cl, su2_cd, mod_cd, su2_cm, mod_cm = [], [], [], [], [], [], []
    for sn, mnames in pairs:
        m = markers.get(sn, {})
        cl_m = cd_m = cm_m = 0.0
        for nm in mnames:
            L = loads[nm]
            f = L.force
            comp = comps[nm]
            cl_m += (f @ Lh) / QS
            cd_m += (f @ (-Dir)) / QS
            R = np.array(comp.center) - mr.CG
            My = np.cross(R, f)[1]
            if comp.kind == "Wing":
                My += 0.012 * (mm["Q"] * (math.cos(L.aoa_deg * mr.D2R) ** 2)) * comp.area * mr.REF_MAC * (
                    1.0 + 0.5 * math.sin(L.aoa_deg * mr.D2R) ** 2)
            cm_m += My / (QS * mr.REF_MAC)
        labels.append(sn.replace("R", "")); su2_cl.append(m.get("CL", 0)); mod_cl.append(cl_m)
        su2_cd.append(m.get("CD", 0)); mod_cd.append(cd_m); su2_cm.append(m.get("CMy", 0)); mod_cm.append(cm_m)
    x = np.arange(len(labels)); w = 0.38
    fig, axes = plt.subplots(1, 3, figsize=(15, 4.6))
    for ax, a, b, title in [(axes[0], su2_cl, mod_cl, "Lift contribution CL"),
                            (axes[1], su2_cd, mod_cd, "Drag contribution CD (Euler vs model)"),
                            (axes[2], su2_cm, mod_cm, "Pitch moment CMy")]:
        ax.bar(x - w / 2, a, w, label="SU2", color="#1f77b4")
        ax.bar(x + w / 2, b, w, label="model", color="#ff7f0e")
        ax.set_xticks(x); ax.set_xticklabels(labels, rotation=45, ha="right", fontsize=8)
        ax.set_title(title); ax.grid(True, axis="y", alpha=0.3); ax.legend(fontsize=8)
        ax.axhline(0, color="k", lw=0.5)
    fig.suptitle("F-35A component loads at 11 km M0.8 AoA 5.39 deg (SU2 half-fine x2 vs model)")
    fig.tight_layout()
    p = os.path.join(OUT, "F35A_SU2_components.png")
    fig.savefig(p, dpi=150)
    plt.close(fig)
    print("wrote", p)
    return labels, su2_cl, mod_cl, su2_cd, mod_cd, su2_cm, mod_cm


def fig_isolated():
    fig, axes = plt.subplots(2, 2, figsize=(11, 8.5))
    alphas = np.linspace(0, 6.2, 25)
    for mach, color in [(0.3, "#d62728"), (0.8, "#1f77b4")]:
        # wing
        for ax, grp, names in [(axes[0, 0], "wing", ["WingInnerR", "WingInnerL", "WingOuterR", "WingOuterL"]),
                               (axes[0, 1], "stab", ["StabilatorR", "StabilatorL"])]:
            a_s, cl_s, cd_s = [], [], []
            for a in [0.0, 2.0, 4.0, 6.0]:
                d = load(f"{grp}/runs/m{mach}_a{a}")
                if d:
                    t, _ = su2_forces(d); a_s.append(a); cl_s.append(t["CL"]); cd_s.append(t["CD"])
            cls, cds = [], []
            for a in alphas:
                fg, per, Q = model_group_force(mach, a, 0.0, set(names))
                c = body_to_coeff(sum(per.values(), np.zeros(3)), Q, a, 0.0)
                cls.append(c[0]); cds.append(c[2])
            ax.plot(alphas, cls, "-", color=color, label=f"model M{mach}")
            ax.plot(a_s, cl_s, "o", color=color, label=f"SU2 M{mach}")
        # vtail
        b_s, cfy_s, cmz_s = [], [], []
        for b in [0.0, 2.0, 4.0, 8.0]:
            d = load(f"vtail/runs/m{mach}_b{b}")
            if d:
                t, _ = su2_forces(d); b_s.append(b); cfy_s.append(t["CFy"])
        bm, cfym = [], []
        for b in [0, 2, 4, 6, 8]:
            fg, per, Q = model_group_force(mach, 0.0, -float(b), {"VerticalTailR", "VerticalTailL"})
            c = body_to_coeff(sum(per.values(), np.zeros(3)), Q, 0.0, -float(b))
            bm.append(b); cfym.append(c[1])
        axes[1, 0].plot(bm, cfym, "-", color=color, label=f"model -beta M{mach}")
        axes[1, 0].plot(b_s, cfy_s, "o", color=color, label=f"SU2 AoS=+beta M{mach}")
    axes[0, 0].set_title("Isolated wing (4 box panels) CL vs AoA"); axes[0, 0].set_xlabel("AoA deg"); axes[0, 0].set_ylabel("CL")
    axes[0, 1].set_title("Isolated stabilators (2 boxes) CL vs AoA"); axes[0, 1].set_xlabel("AoA deg"); axes[0, 1].set_ylabel("CL")
    axes[1, 0].set_title("Isolated canted fins (2 boxes) side force vs sideslip"); axes[1, 0].set_xlabel("|AoS| deg (SU2 + / model -)"); axes[1, 0].set_ylabel("CFy")
    # fuselage group lift
    for mach, color, mk in [(0.3, "#d62728", "s"), (0.8, "#1f77b4", "D")]:
        fa, fcl, fcd = [], [], []
        for a in [0.0, 5.39]:
            d = load(f"fuselage/runs/m{mach}_a{a}")
            if d:
                t, _ = su2_forces(d); fa.append(a); fcl.append(t["CL"]); fcd.append(t["CD"])
        axes[1, 1].plot(fa, fcl, mk + "-", color=color, label=f"SU2 fuselage group M{mach}")
    axes[1, 1].axhline(0, color="k", lw=0.5, ls="--", label="model fuselage (CL=0)")
    axes[1, 1].set_title("Isolated fuselage group (5 boxes): lift at AoA (model: 0)"); axes[1, 1].set_xlabel("AoA deg"); axes[1, 1].set_ylabel("CL")
    for ax in axes.flat:
        ax.grid(True, alpha=0.3); ax.legend(fontsize=7)
        ax.axhline(0, color="k", lw=0.5)
    fig.tight_layout()
    p = os.path.join(OUT, "F35A_SU2_isolated_groups.png")
    fig.savefig(p, dpi=150)
    plt.close(fig)
    print("wrote", p)


if __name__ == "__main__":
    collect_summary()
    fig_full_sweeps()
    comp = fig_components()
    fig_isolated()
    with open(os.path.join(OUT, "components_at_cruise.json"), "w") as f:
        json.dump({"labels": comp[0], "su2_cl": comp[1], "model_cl": comp[2],
                   "su2_cd": comp[3], "model_cd": comp[4], "su2_cmy": comp[5], "model_cmy": comp[6]}, f, indent=1)
