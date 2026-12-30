"""Python mirror of the CosmFoundry F-35A distributed component aero model.

Mirrors AircraftComponentForce() in
Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp and the F-35A
component table in CosmVesselPartCatalog.cpp.  Used to evaluate the game model
at the same (Mach, alpha, beta) conditions as the SU2 CFD runs.
"""
from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import List, Tuple

import numpy as np

D2R = math.pi / 180.0
R2D = 180.0 / math.pi
PI = math.pi

# Reference / calibration constants (CosmVesselPartCatalog.cpp, f35a).
REF_AREA = 42.7
REF_MAC = 4.17
REF_SPAN = 10.722
CG = np.array([0.0, 0.0, -0.735])
STALL_DEG = 20.0
CL_PEAK = 1.25
LIFT_SLOPE = 3.6
TAIL_LIFT_SLOPE = 3.6
VERT_LIFT_SLOPE = 2.8
DOWNWASH = 0.30
INDUCED_FACTOR = 1.0
PITCH_DAMPING = 5.0
ROLL_DAMPING = 0.35


def quat_rot(q, v):
    """UE FQuat(x,y,z,w) rotation of vector v (right-handed formula)."""
    x, y, z, w = q
    R = np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])
    return R @ np.asarray(v, float)


def rotx(deg):
    a = deg * D2R * 0.5
    return (math.sin(a), 0.0, 0.0, math.cos(a))


def rotz(deg):
    a = deg * D2R * 0.5
    return (0.0, 0.0, math.sin(a), math.cos(a))


@dataclass
class Comp:
    name: str
    kind: str  # Fuselage, Intake, LERX, Wing, Stabilator, VerticalTail, Nozzle
    center: Tuple[float, float, float]
    size: Tuple[float, float, float]
    quat: Tuple[float, float, float, float]
    area: float = 0.0
    side: float = 0.0
    drag: float = 0.0
    wave: float = 0.0
    kind_id: int = 0


def f35_components() -> List[Comp]:
    """Exact table from CosmVesselPartCatalog.cpp AddComp() calls."""
    return [
        Comp("FuselageNose", "Fuselage", (0.0, 0.0, 5.55), (1.10, 1.30, 4.10), quat_id(), 0.0, 5.0, 0.10, 0.10, 0),
        Comp("FuselageCockpit", "Fuselage", (0.20, 0.0, 3.00), (1.72, 2.35, 2.90), quat_id(), 0.0, 4.0, 0.12, 0.10, 0),
        Comp("FuselageCenter", "Fuselage", (0.0, 0.0, -0.50), (1.85, 2.15, 3.90), quat_id(), 0.0, 9.0, 0.24, 0.16, 0),
        Comp("FuselageAft", "Fuselage", (-0.05, 0.0, -4.20), (1.55, 1.85, 3.90), quat_id(), 0.0, 4.0, 0.20, 0.14, 0),
        Comp("Nozzle", "Nozzle", (0.0, 0.0, -6.95), (1.05, 1.05, 1.80), quat_id(), 0.0, 1.0, 0.08, 0.061, 6),
        Comp("IntakeR", "Intake", (-0.02, 1.42, 2.35), (0.92, 0.72, 2.70), quat_id(), 0.0, 0.0, 0.0, 0.0, 1),
        Comp("IntakeL", "Intake", (-0.02, -1.42, 2.35), (0.92, 0.72, 2.70), quat_id(), 0.0, 0.0, 0.0, 0.0, 1),
        Comp("LERXR", "LERX", (0.0, 1.35, 2.60), (0.14, 0.72, 3.40), rotx(-35.0), 0.0, 0.0, 0.0, 0.0, 2),
        Comp("LERXL", "LERX", (0.0, -1.35, 2.60), (0.14, 0.72, 3.40), rotx(35.0), 0.0, 0.0, 0.0, 0.0, 2),
        Comp("WingInnerR", "Wing", (-0.32, 1.86, 0.05), (0.24, 2.78, 4.40), rotx(-4.0), 12.5, 0.0, 0.06, 0.18, 3),
        Comp("WingInnerL", "Wing", (-0.32, -1.86, 0.05), (0.24, 2.78, 4.40), rotx(4.0), 12.5, 0.0, 0.06, 0.18, 3),
        Comp("WingOuterR", "Wing", (-0.36, 3.90, -0.84), (0.16, 2.20, 2.90), rotx(-15.0), 8.85, 0.0, 0.0397, 0.18, 3),
        Comp("WingOuterL", "Wing", (-0.36, -3.90, -0.84), (0.16, 2.20, 2.90), rotx(15.0), 8.85, 0.0, 0.0397, 0.18, 3),
        Comp("StabilatorR", "Stabilator", (-0.12, 1.95, -5.735), (0.18, 2.70, 2.40), rotx(-10.0), 5.25, 0.0, 0.0, 0.0, 4),
        Comp("StabilatorL", "Stabilator", (-0.12, -1.95, -5.735), (0.18, 2.70, 2.40), rotx(10.0), 5.25, 0.0, 0.0, 0.0, 4),
        Comp("VerticalTailR", "VerticalTail", (0.50, 1.42, -5.735), (2.45, 0.16, 2.10), rotz(25.0), 3.00, 0.0, 0.0, 0.0, 5),
        Comp("VerticalTailL", "VerticalTail", (0.50, -1.42, -5.735), (2.45, 0.16, 2.10), rotz(-25.0), 3.00, 0.0, 0.0, 0.0, 5),
    ]


def quat_id():
    return (0.0, 0.0, 0.0, 1.0)


def table_lookup(xs, ys, x):
    if x <= xs[0]:
        return ys[0]
    if x >= xs[-1]:
        return ys[-1]
    hi = 1
    while hi < len(xs) - 1 and xs[hi] < x:
        hi += 1
    span = xs[hi] - xs[hi - 1]
    t = (x - xs[hi - 1]) / span if span > 1e-9 else 0.0
    return ys[hi - 1] + (ys[hi] - ys[hi - 1]) * t


def lift_mach_factor(m):
    M = [0.0, 0.6, 0.85, 1.0, 1.15, 1.4, 1.6, 2.0, 2.5, 3.0]
    L = [1.0, 1.02, 1.07, 1.15, 1.08, 0.86, 0.72, 0.52, 0.40, 0.33]
    return table_lookup(M, L, m)


def wave_shape(m):
    peak = math.exp(-((m - 1.05) / 0.17) ** 2) if m <= 1.05 else math.exp(-((m - 1.05) / 0.55) ** 2)
    return peak + 0.25 * min(max((m - 1.2) / 1.3, 0.0), 1.0)


def wing_cl(alpha, stall, cl_peak, cla):
    a = abs(alpha)
    sgn = 1.0 if alpha >= 0 else -1.0
    if a <= stall:
        return min(max(cla * alpha, -cl_peak), cl_peak)
    cl_stall = sgn * min(cla * stall, cl_peak)
    t = min(max((a - stall) / (7.0 * D2R), 0.0), 1.0)
    blend = t * t * (3 - 2 * t)
    return cl_stall + (1.05 * math.sin(2 * alpha) - cl_stall) * blend


@dataclass
class Load:
    name: str
    kind: str
    force: np.ndarray
    point: np.ndarray
    aoa_deg: float = 0.0
    cl: float = 0.0


@dataclass
class Result:
    force: np.ndarray
    moment: np.ndarray
    loads: List[Load]


def cross(a, b):
    return np.cross(a, b)


def unit(v):
    n = np.linalg.norm(v)
    return v / n if n > 1e-12 else v


def aircraft_component_force(comps: List[Comp], D, Omega, Q, Speed, Mach,
                             rho_free_comp=False) -> Result:
    """Exact mirror of AircraftComponentForce().

    D: unit flow direction in part axes (game convention: gravity-free
       velocity direction of the air relative to the craft; for alpha>0
       D = (-sin alpha, 0, cos alpha)).
    Omega: angular velocity in part axes (rad/s).
    Q: dynamic pressure 0.5*rho*V^2 (Pa).
    """
    D = np.asarray(D, float)
    Omega = np.asarray(Omega, float)
    S = REF_AREA
    Span = REF_SPAN
    AR = min(max(Span * Span / S, 0.5), 12.0)
    MAC = REF_MAC
    Dp2 = D[0] ** 2 + D[2] ** 2
    Dp = math.sqrt(Dp2)
    Alpha = math.atan2(-D[0], D[2]) if Dp > 1e-4 else 0.0
    Stall = STALL_DEG * D2R
    CLPeak = CL_PEAK
    MachF = lift_mach_factor(Mach)
    Wave = wave_shape(Mach)
    V2Ref = max(Speed * Speed, 1e-6)

    F = np.zeros(3)
    M = np.zeros(3)
    loads: List[Load] = []

    def record(c: Comp, f: np.ndarray, aoa_deg: float, cl: float):
        nonlocal F, M
        F = F + f
        R = np.array(c.center) - CG
        M = M + cross(R, f)
        loads.append(Load(c.name, c.kind, f, np.array(c.center), aoa_deg, cl))

    # Pass 1: wings
    WingAreaUsed = 0.0
    WingLiftSum = 0.0
    wing_data = []
    for c in comps:
        if c.kind != "Wing" or c.area <= 0:
            continue
        R = np.array(c.center) - CG
        V = D * Speed + cross(Omega, R)
        VLen = np.linalg.norm(V)
        Dl = V / VLen if VLen > 1e-6 else D
        Dp2i = Dl[0] ** 2 + Dl[2] ** 2
        Alphai = math.atan2(-Dl[0], Dl[2]) if Dp2i > 1e-8 else 0.0
        CLi = wing_cl(Alphai, Stall, CLPeak, LIFT_SLOPE * MachF * Dp2i)
        wing_data.append((c, Dl, Alphai, Dp2i, CLi))
        WingAreaUsed += c.area
        WingLiftSum += c.area * CLi
    WingCLAvg = WingLiftSum / WingAreaUsed if WingAreaUsed > 1e-9 else 0.0
    CDi = WingCLAvg ** 2 * INDUCED_FACTOR / (PI * AR * 0.85)
    for c, Dl, Alphai, Dp2i, CLi in wing_data:
        StallFrac = min(max((abs(Alphai) - 0.55 * Stall) / (0.75 * Stall), 0.0), 1.0)
        CDSep = 0.45 * math.sin(Alphai) ** 2 * StallFrac
        LiftDir = np.array([math.cos(Alphai), 0.0, math.sin(Alphai)])
        Fi = (LiftDir * (Q * Dp2i * c.area * CLi)
              - Dl * (Q * c.area * (CDi + CDSep))
              - Dl * (Q * (c.drag + c.wave * Wave)))
        record(c, Fi, Alphai * R2D, CLi)
        M[1] += 0.012 * (Q * Dp2i) * c.area * MAC * (1.0 + 0.5 * math.sin(Alphai) ** 2)
        M[1] -= Q * c.area * MAC * MAC * PITCH_DAMPING * Omega[1] / (2.0 * max(Speed, 1.0))
        M[2] -= Q * c.area * Span * Span / (2.0 * max(Speed, 1.0)) * ROLL_DAMPING * Omega[2]

    # Pass 2: stabilators, fins, bodies
    for c in comps:
        if c.kind == "Wing":
            continue
        R = np.array(c.center) - CG
        V = D * Speed + cross(Omega, R)
        V2 = float(V @ V)
        Ratio = V2 / V2Ref
        Dl = V / math.sqrt(V2) if V2 > 1e-8 else D
        if c.kind == "Stabilator":
            if c.area <= 0.0 or TAIL_LIFT_SLOPE <= 0.0 or V2 <= 1e-4 or Speed <= 0.05:
                continue
            AlphaT = math.atan2(-Dl[0], max(Dl[2], 0.05))
            Eps = min(max(DOWNWASH, 0.0), 1.0) * Alpha
            CLt = 0.95 * math.tanh(TAIL_LIFT_SLOPE * (AlphaT - Eps) / 0.95)
            Qt = Q * Ratio
            LiftDirT = np.array([math.cos(AlphaT), 0.0, math.sin(AlphaT)])
            CDt = 0.010 + 0.9 * CLt * CLt / (PI * 4.0 * 0.8)
            Ft = LiftDirT * (Qt * c.area * CLt) - Dl * (Qt * c.area * CDt)
            record(c, Ft, AlphaT * R2D, CLt)
        elif c.kind == "VerticalTail":
            if c.area <= 0.0 or VERT_LIFT_SLOPE <= 0.0 or V2 <= 1e-4 or Speed <= 0.05:
                continue
            BetaV = math.asin(min(max(Dl[1], -1.0), 1.0))
            CLv = min(max(-VERT_LIFT_SLOPE * BetaV, -1.0), 1.0)
            Fv = np.array([0.0, Q * Ratio * c.area * CLv, 0.0])
            record(c, Fv, BetaV * R2D, CLv)
        else:
            Ff = np.zeros(3)
            Beta = math.asin(min(max(Dl[1], -1.0), 1.0))
            if c.side > 0.0:
                Ff[1] += -Q * Ratio * (c.side * 0.6) * abs(math.sin(Beta)) * math.sin(Beta)
                Ff -= Dl * (Q * Ratio * c.side * 0.30 * abs(Dl[1]) ** 3)
            Ff -= Dl * (Q * (c.drag + c.wave * Wave))
            record(c, Ff, Beta * R2D, 0.0)

    return Result(F, M, loads)


def solve_condition(mach=0.8, aoa_deg=5.39, beta_deg=0.0, rho=0.3639, sound=295.07,
                    omega=(0.0, 0.0, 0.0), comps: List[Comp] | None = None):
    """Evaluate the model like CosmVesselAero::SolveParts for a single aircraft part.

    Returns dict with game-convention force components and coefficients:
      F_body = raw force in part axes (N), M_body about CG (N m),
      Q = dynamic pressure, drag = -dot(F, Dir), lift = F - drag*Dir...
    """
    if comps is None:
        comps = f35_components()
    A = aoa_deg * D2R
    B = beta_deg * D2R
    Dir = np.array([-math.sin(A) * math.cos(B), math.sin(B), math.cos(A) * math.cos(B)])
    speed = mach * sound
    Q = 0.5 * rho * speed * speed
    res = aircraft_component_force(comps, Dir, np.array(omega, float), Q, speed, mach)
    drag_dir = -Dir
    drag = float(res.force @ drag_dir)
    lift_vec = res.force - drag_dir * drag
    lift = np.linalg.norm(lift_vec)
    return {
        "mach": mach, "aoa_deg": aoa_deg, "beta_deg": beta_deg, "rho": rho, "sound": sound,
        "speed": speed, "Q": Q, "Dir": Dir, "F": res.force, "M": res.moment,
        "drag": drag, "lift": lift, "lift_vec": lift_vec,
        "CL": lift / (Q * REF_AREA), "CD": drag / (Q * REF_AREA),
        "Cm": res.moment[1] / (Q * REF_AREA * REF_MAC),
        "loads": res.loads,
    }


def atmosphere_foundry1(alt_m=11000.0):
    """Same atmosphere the Part.F35A test uses (Foundry-1 body, 11 km)."""
    import sys
    # Implemented in atmo_ref.py; kept separate to avoid duplication.
    from atmo_ref import sample_air
    return sample_air(1201.0 + alt_m)


if __name__ == "__main__":
    # Quick self-check against known test log outputs.
    atm = None
    try:
        from atmo_ref import sample_air
        air = sample_air(1201.0 + 11000.0)
        rho, sound = air["density"], air["sound"]
    except Exception as e:
        print("atmo_ref unavailable:", e)
        rho, sound = 0.3639, 295.07
    # 11 km M0.8 trim by bisection on projected lift = 18370*9.81
    W = 18370.0 * 9.81
    lo, hi = -2.0, 20.0
    for _ in range(50):
        mid = 0.5 * (lo + hi)
        r = solve_condition(0.8, mid, 0.0, rho, sound)
        A = mid * D2R
        lift_proj = r["lift"] if True else 0
        # projected lift = F.LiftLocal.X*cos + Z*sin
        F = r["F"]
        lp = F[0] * math.cos(A) + F[2] * math.sin(A)
        if lp < W:
            lo = mid
        else:
            hi = mid
    aoa = 0.5 * (lo + hi)
    r = solve_condition(0.8, aoa, 0.0, rho, sound)
    print(f"trim AoA {aoa:.2f} deg, CL {r['CL']:.3f}, Cd {r['CD']:.4f}, L/D {r['CL']/r['CD']:.2f}, drag {r['drag']/1000:.1f} kN")
    for m in (0.3, 1.05, 1.6):
        r = solve_condition(m, 0.0, 0.0, 1.225, 340.0)
        print(f"M{m} Cd0 {r['CD']:.5f}")
    r = solve_condition(0.3, 2.0, 0.0, 1.225, 340.0)
    print(f"alpha=2 slope {r['CL']/(2*D2R):.3f}/rad; lift {r['lift']:.1f} N")
