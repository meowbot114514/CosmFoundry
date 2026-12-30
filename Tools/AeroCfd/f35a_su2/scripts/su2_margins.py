"""Compute game-style static margin probes from SU2 force coefficients."""
import json, math, os
import numpy as np

BASE = os.environ.get("SU2_F35_CASES", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_f35\cases") + r"\full"
UP = np.array([1.0, 0.0, 0.0])
FWD = np.array([0.0, 0.0, 1.0])
RIGHT = np.array([0.0, 1.0, 0.0])
A = np.array([[0.0, 0.0, -1.0], [0.0, 1.0, 0.0], [1.0, 0.0, 0.0]])  # body -> su2
MAC = 4.17
R2 = 2.0 * math.pi / 180.0


def su2_force_body(tag, scale=1.0):
    d = json.load(open(os.path.join(BASE, tag, "result.json")))
    t = d["forces"]["total"]
    # free-stream velocity direction in SU2 frame
    h = d["history"]
    # compute from log? use known AoS/AoA from args
    a = d["args"]["aoa"] * math.pi / 180.0
    b = d["args"]["beta"] * math.pi / 180.0
    V = np.array([math.cos(a) * math.cos(b), math.cos(a) * math.sin(b), math.sin(a)])
    # verify against log line
    log = open(os.path.join(BASE, tag, "run.log"), errors="ignore").read()
    import re
    m = re.search(r"Free-stream velocity:\s*\(([^)]*)\)", log) or re.search(r"Free-stream velocity:\s*\(([^)]*)\)", open(os.path.join(BASE, tag, "forces_breakdown.dat"), errors="ignore").read())
    if m:
        v = np.array([float(x) for x in m.group(1).split(",")])
        V = v / np.linalg.norm(v)
    # wind axes in SU2 frame
    zhat = np.array([0.0, 0.0, 1.0])
    xhat = np.array([1.0, 0.0, 0.0])
    yhat = np.array([0.0, 1.0, 0.0])
    # lift direction: component of z perpendicular to V (for AoA/AoS generic SU2 uses z-up frame)
    Lhat = zhat - V * (zhat @ V)
    Lhat /= np.linalg.norm(Lhat)
    Shat = np.cross(V, Lhat)  # right-hand side direction
    # SU2 CSF convention: check sign via force: side direction in SU2 is +y for beta=0: V=(1,0,0), z=(0,0,1): V x L = (1,0,0)x(0,0,1)=(0,-1,0)
    # so choose Shat = y - projection instead:
    Shat = yhat - V * (yhat @ V)
    Shat /= np.linalg.norm(Shat)
    cd, cl, csf = t["CD"], t["CL"], t["CSF"]
    F_su2 = cd * V + cl * Lhat + csf * Shat
    M_su2 = np.array([t["CMx"], t["CMy"], t["CMz"]]) * MAC  # coefficient * MAC
    F = A.T @ F_su2 * scale
    M = A.T @ M_su2 * scale
    return F, M


def probe_margin(Fp, Mp, Fm, Mm, axis):
    ang = R2
    Along = FWD * math.cos(ang)
    Across = axis * math.sin(ang)
    Dp = (Along + Across) / np.linalg.norm(Along + Across)
    Dm = (Along - Across) / np.linalg.norm(Along - Across)
    Lp = Fp - Dp * (Fp @ Dp)
    Lm = Fm - Dm * (Fm @ Dm)
    Trans = axis * math.cos(ang)
    Axial = FWD * math.sin(ang)
    Slope = Lp @ (Trans - Axial) - Lm @ (Trans + Axial)
    DT = Mp - Mm
    return -float(DT @ np.cross(FWD, axis)) / (Slope * MAC), Slope


if __name__ == "__main__":
    # pitch probe: Dp = (+sin2,0,cos2) -> game AoA = -2 -> SU2 AoA=-2; Dm -> SU2 AoA=+2
    Fp, Mp = su2_force_body("hfine_m08_am2", 2.0)
    Fm, Mm = su2_force_body("hfine_m08_a2.0", 2.0)
    p, s = probe_margin(Fp, Mp, Fm, Mm, UP)
    print("SU2 M0.8 pitch margin", round(p, 4), "MAC (slope", s, ")")
    # yaw probe: Dp=(0,+sin2,cos2) game beta=+2 -> SU2 AoS=-2
    Fp, Mp = su2_force_body("fine_m08_bm2", 1.0)
    Fm, Mm = su2_force_body("fine_m08_b2", 1.0)
    y, s = probe_margin(Fp, Mp, Fm, Mm, RIGHT)
    print("SU2 M0.8 yaw margin", round(y, 4), "MAC (slope", s, ")")
    # also directly show coefficients for b=+-2
    for tag in ("fine_m08_b2", "fine_m08_bm2"):
        d = json.load(open(os.path.join(BASE, tag, "result.json")))
        t = d["forces"]["total"]
        print(tag, "CL", round(t["CL"], 4), "CD", round(t["CD"], 4), "CSF", round(t["CSF"], 4), "CMz", round(t["CMz"], 4))
