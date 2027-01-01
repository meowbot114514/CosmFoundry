"""Build summary CSV and comparison PNG figures for the F/A-18D SU2 validation."""
from __future__ import annotations

import csv
import json
import os
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(HERE))
import model_ref as mr
from analyze import (BASE, cond_props, load, model_at, model_group, su2_forces,
                     PRESETS_NAMES, per_component_cruise, slope_stats)

RES = Path(os.environ.get("FA18D_SU2_RESULTS", str(ROOT / "Tools/AeroCfd/fa18d_su2/results")))
OUT = Path(os.environ.get("FA18D_SU2_ASSETS", str(ROOT / "Docs/Verification")))
OUT.mkdir(parents=True, exist_ok=True)


def write_csv(comp):
    cases = comp["cases"]
    if not cases:
        print("no cases")
        return
    csvp = RES / "su2_fa18d_cases.csv"
    with open(csvp, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(cases[0].keys()))
        w.writeheader()
        for r in cases:
            w.writerow(r)
    print("wrote", csvp, len(cases), "cases")


def fig_full(comp):
    full = comp["full"]
    fig, axes = plt.subplots(1, 3, figsize=(15.5, 4.7))
    alphas = np.linspace(-2.5, 8.5, 60)
    for mach, color, mstyle in ((0.8, "#1f77b4", "o"), (0.3, "#d62728", "s")):
        rows = full[str(mach)]["rows"]
        if not rows:
            continue
        a_s = [r["aoa"] for r in rows]
        cl_s = [r["su2_CL"] for r in rows]; cd_s = [r["su2_CD"] for r in rows]; cm_s = [r["su2_CMy"] for r in rows]
        mc = [model_at(mach, a) for a in alphas]
        lbl = f"M{mach} ({'11 km' if mach == 0.8 else 'sea level'})"
        axes[0].plot(alphas, [m["CL"] for m in mc], "-", color=color, lw=1.5, label=f"model {lbl}")
        axes[0].plot(a_s, cl_s, mstyle, color=color, ms=6, label=f"SU2 {lbl}")
        axes[1].plot([m["CD"] for m in mc], [m["CL"] for m in mc], "-", color=color, lw=1.5, label=f"model {lbl}")
        axes[1].plot(cd_s, cl_s, mstyle, color=color, ms=6, label=f"SU2 {lbl}")
        axes[2].plot([m["CL"] for m in mc], [m["Cm"] for m in mc], "-", color=color, lw=1.5, label=f"model {lbl}")
        axes[2].plot(cl_s, cm_s, mstyle, color=color, ms=6, label=f"SU2 {lbl}")
        st = full[str(mach)]["stats"]
        if st:
            axes[2].annotate(f"M{mach}: SM SU2 {st['su2_static_margin_fit']:+.3f} / model {st['model_static_margin_fit']:+.3f} MAC",
                             xy=(0.03, 0.05 if mach == 0.8 else 0.16), xycoords="axes fraction", fontsize=7.5, color=color)
    axes[0].set_xlabel("AoA (deg)"); axes[0].set_ylabel("CL"); axes[0].set_title("Lift curve (clean, stabilator 0°)")
    axes[1].set_xlabel("CD (Euler vs model incl. Cd0)"); axes[1].set_ylabel("CL"); axes[1].set_xscale("log")
    axes[1].set_xticks([0.03, 0.05, 0.1, 0.2, 0.4])
    axes[1].set_xticklabels(["0.03", "0.05", "0.1", "0.2", "0.4"])
    axes[1].xaxis.set_minor_formatter(matplotlib.ticker.NullFormatter())
    axes[1].set_xlim(0.026, 0.5)
    axes[1].set_title("Drag polar (log CD)")
    axes[2].set_xlabel("CL"); axes[2].set_ylabel("CMy / Cm (+ nose-up)")
    axes[2].set_title("Pitching moment & static margin")
    for ax in axes:
        ax.grid(True, alpha=0.3); ax.legend(fontsize=7); ax.axhline(0, color="k", lw=0.5)
    fig.suptitle("F/A-18D: SU2 component-box Euler vs game distributed aero model (AoA sweeps, half-fine mesh x2)", fontsize=11.5)
    fig.tight_layout(rect=(0, 0, 1, 0.95))
    p = OUT / "FA18D_SU2_full_sweeps.png"
    fig.savefig(p, dpi=150); plt.close(fig); print("wrote", p)


def fig_components(comp):
    all_rows = comp["components_cruise"]
    if not all_rows:
        return
    total = next((r for r in all_rows if r["label"] == "TOTAL"), None)
    rows = [r for r in all_rows if r["label"] != "TOTAL"]
    labels = [r["label"] for r in rows]
    x = np.arange(len(labels)); w = 0.38
    fig, axes = plt.subplots(1, 3, figsize=(16, 4.9))
    for ax, key, title in [(axes[0], "CL", "Lift contribution CL"), (axes[1], "CD", "Drag contribution CD"),
                           (axes[2], "CMy", "Pitch moment CMy")]:
        a = [r[f"su2_{key}"] for r in rows]; b = [r[f"model_{key}"] for r in rows]
        ax.bar(x - w / 2, a, w, label="SU2 (Euler)", color="#1f77b4")
        ax.bar(x + w / 2, b, w, label="game model", color="#ff7f0e")
        ax.set_xticks(x); ax.set_xticklabels(labels, rotation=55, ha="right", fontsize=7)
        ax.set_title(title); ax.grid(True, axis="y", alpha=0.3); ax.legend(fontsize=7.5)
        ax.axhline(0, color="k", lw=0.5); ax.tick_params(axis="y", labelsize=7)
    subtitle = ("F/A-18D component loads at 11 km M0.8 AoA 5.71° (SU2 half-fine x2 vs model, clean config)")
    if total:
        subtitle += (f"\nTOTAL: SU2 CL {total['su2_CL']:.4f} · CD {total['su2_CD']:.4f} · CMy {total['su2_CMy']:+.4f}"
                     f"   |   model CL {total['model_CL']:.4f} · CD {total['model_CD']:.4f} · Cm {total['model_CMy']:+.4f}")
    fig.suptitle(subtitle, fontsize=11.5)
    fig.tight_layout(rect=(0, 0, 1, 0.91))
    p = OUT / "FA18D_SU2_components.png"
    fig.savefig(p, dpi=150); plt.close(fig); print("wrote", p)


def fig_isolated(comp):
    iso = comp["isolated"]
    fig, axes = plt.subplots(2, 2, figsize=(12.5, 9.0))
    # wing
    ax = axes[0, 0]
    for mach, color, mk in ((0.8, "#1f77b4", "o"), (0.3, "#d62728", "s")):
        rr = [r for r in iso["wing"] if r["mach"] == mach]
        if not rr:
            continue
        aa = np.linspace(min(r["aoa"] for r in rr) - 0.2, max(r["aoa"] for r in rr) + 0.2, 30)
        ax.plot(aa, [model_group(mach, a, 0.0, set(PRESETS_NAMES["wing"]))["CL"] for a in aa], "-", color=color,
                label=f"model M{mach}")
        ax.plot([r["aoa"] for r in rr], [r["su2_CL"] for r in rr], mk, color=color, ms=6, label=f"SU2 M{mach}")
    ax.set_title("Isolated wing (4 boxes, full mesh): CL vs AoA"); ax.set_xlabel("AoA deg"); ax.set_ylabel("CL")
    # stab
    ax = axes[0, 1]
    for mach, color, mk in ((0.8, "#1f77b4", "o"), (0.3, "#d62728", "s")):
        rr = [r for r in iso["stab"] if r["mach"] == mach]
        if not rr:
            continue
        rr_sorted = sorted(rr, key=lambda r: r["aoa"])
        ax.plot([r["aoa"] for r in rr_sorted], [r["su2_CL"] for r in rr_sorted], mk + "-", color=color, ms=6,
                label=f"SU2 M{mach}")
        aa = np.linspace(0, 6.2, 25)
        ax.plot(aa, [model_group(mach, a, 0.0, set(PRESETS_NAMES["stab"]))["CL"] for a in aa], "--", color=color,
                lw=1.2, label=f"model M{mach}")
    ax.set_title("Isolated stabilators (2 boxes): CL vs AoA"); ax.set_xlabel("AoA deg"); ax.set_ylabel("CL")
    # vtail
    ax = axes[1, 0]
    for mach, color, mk in ((0.8, "#1f77b4", "o"), (0.3, "#d62728", "s")):
        rr = [r for r in iso["vtail"] if r["mach"] == mach]
        if not rr:
            continue
        rr = sorted(rr, key=lambda r: r["aos_su2"])
        ax.plot([r["aos_su2"] for r in rr], [r["su2_CFy"] for r in rr], mk + "-", color=color, ms=6,
                label=f"SU2 AoS M{mach}")
        bb = np.linspace(0, 8.2, 25)
        ax.plot(bb, [model_group(mach, 0.0, -b, set(PRESETS_NAMES["vtail"]))["CFy"] for b in bb], "--",
                color=color, lw=1.2, label=f"model β=−AoS M{mach}")
    ax.set_title("Isolated fins + rudders (4 boxes): side force vs |sideslip|")
    ax.set_xlabel("|AoS| deg (SU2 + / model −β)"); ax.set_ylabel("CFy")
    # fuselage group
    ax = axes[1, 1]
    for mach, color, mk in ((0.8, "#1f77b4", "o"), (0.3, "#d62728", "s")):
        rr = [r for r in iso["fuselage"] if r["mach"] == mach]
        if not rr:
            continue
        ax.plot([r["aoa"] for r in rr], [r["su2_CL"] for r in rr], mk + "-", color=color, ms=6,
                label=f"SU2 M{mach}")
        aa = np.linspace(0, 6.0, 25)
        ax.plot(aa, [model_group(mach, a, 0.0, set(PRESETS_NAMES["fuselage"]))["CL"] for a in aa], "--",
                color=color, lw=1.2, label=f"model M{mach}")
    ax.set_title("Isolated fuselage group (10 boxes incl. LEX): CL vs AoA")
    ax.set_xlabel("AoA deg"); ax.set_ylabel("CL")
    for ax in axes.flat:
        ax.grid(True, alpha=0.3); ax.legend(fontsize=7); ax.axhline(0, color="k", lw=0.5)
    fig.suptitle("F/A-18D isolated component groups: SU2 Euler boxes vs distributed model", fontsize=12)
    fig.tight_layout(rect=(0, 0, 1, 0.95))
    p = OUT / "FA18D_SU2_isolated_groups.png"
    fig.savefig(p, dpi=150); plt.close(fig); print("wrote", p)


def main():
    comp = json.loads((RES / "su2_model_comparison.json").read_text(encoding="utf-8"))
    write_csv(comp)
    fig_full(comp)
    fig_components(comp)
    fig_isolated(comp)


if __name__ == "__main__":
    main()
