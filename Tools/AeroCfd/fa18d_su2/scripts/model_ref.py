"""Python mirror of the CosmFoundry F/A-18D distributed component aero model.

Mirrors AircraftComponentForce() in CosmVesselAero.cpp, the calibrated
FCosmPartAircraftSpec values in CosmVesselPartCatalog.cpp (fa18d) and the
38-component table in CosmFA18DAirframe.inl.  Used to evaluate the game model
at the same (Mach, alpha, beta, controls) conditions as the SU2 runs.
"""
from __future__ import annotations

import math
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import numpy as np

D2R = math.pi / 180.0
R2D = 180.0 / math.pi
PI = math.pi

# Reference / calibration constants (CosmVesselPartCatalog.cpp, fa18d).
REF_AREA = 37.16
REF_MAC = 3.512
REF_SPAN = 11.43
CG = np.array([-0.35, 0.0, -1.83], dtype=float)
STALL_DEG = 22.0
CL_PEAK = 1.35
LIFT_SLOPE = 3.38
TAIL_LIFT_SLOPE = 2.6
DOWNWASH = 0.32
VERT_LIFT_SLOPE = 2.4
INDUCED_FACTOR = 1.0
PITCH_DAMPING = 2.0
ROLL_DAMPING = 0.45

ROOT = Path(__file__).resolve().parents[4]
AIRFRAME_INL = ROOT / "Plugins/CosmVessel/Source/CosmVessel/Private/CosmFA18DAirframe.inl"
HULLS_JSON = ROOT / "Art/CF25R/fa18d/fa18d_collision_hulls.json"

KIND_TO_ID = {
    "Fuselage": 0, "Intake": 1, "LERX": 2, "Wing": 3, "Stabilator": 4,
    "VerticalTail": 5, "Nozzle": 6, "Flap": 7, "Aileron": 8, "Slat": 9,
    "Rudder": 10, "SpeedBrake": 11, "Other": 12,
}
LIFTING_KINDS = ("Wing", "Aileron", "Flap", "Slat")
# The 28 external airframe boxes (no pylons, no virtual drag/deployment boxes).
EXTERNAL_MOLD_LINE = [
    "FuselageNose", "FuselageCockpit", "FuselageCenter", "FuselageAft",
    "NozzleL", "NozzleR", "IntakeL", "IntakeR", "LEXL", "LEXR",
    "WingInnerL", "WingInnerR", "WingOuterL", "WingOuterR",
    "FlapL", "FlapR", "AileronL", "AileronR",
    "SlatInnerL", "SlatInnerR", "SlatOuterL", "SlatOuterR",
    "StabilatorL", "StabilatorR", "VerticalTailL", "VerticalTailR",
    "RudderL", "RudderR",
]
PYLONS = ["PylonCenter", "PylonInboardL", "PylonInboardR", "PylonOutboardL",
          "PylonOutboardR", "PylonTipL", "PylonTipR"]
VIRTUAL_DRAG_ITEMS = ["SpeedBrake", "LandingGear", "ArrestingHook"]


def quat_rot_matrix(q) -> np.ndarray:
    x, y, z, w = [float(v) for v in q]
    n = math.sqrt(x * x + y * y + z * z + w * w)
    if n <= 1e-15:
        return np.eye(3)
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


@dataclass
class Comp:
    name: str
    kind: str
    center: Tuple[float, float, float]       # real geometry OBB centre
    size: Tuple[float, float, float]         # real OBB extents in local frame
    aero_center: Tuple[float, float, float] = None  # force application point
    quat: Tuple[float, float, float, float] = (0.0, 0.0, 0.0, 1.0)
    oriented: bool = False
    area: float = 0.0
    side: float = 0.0
    drag: float = 0.0
    wave: float = 0.0
    vortex: float = 0.0
    control: float = 0.0
    fold: bool = False
    gear: bool = False
    hook: bool = False

    def __post_init__(self):
        if self.aero_center is None:
            self.aero_center = self.center

    @property
    def kind_id(self) -> int:
        return KIND_TO_ID[self.kind]

    @property
    def drag_total_clean(self) -> float:
        return 0.0 if (self.gear or self.hook) else self.drag

    def corners(self) -> np.ndarray:
        c = np.asarray(self.center, float)
        h = np.asarray(self.size, float) * 0.5
        B = quat_rot_matrix(self.quat)
        local = np.array([[sx * h[0], sy * h[1], sz * h[2]]
                          for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)])
        return c + local @ B.T


_LINE_RE = re.compile(
    r'\{\s*TEXT\("(?P<name>[^"]+)"\)\s*,\s*ECosmAirframeComponent::(?P<kind>\w+)\s*,'
    r'\s*\{\s*(?P<cx>[-\d.eE+]+)\s*,\s*(?P<cy>[-\d.eE+]+)\s*,\s*(?P<cz>[-\d.eE+]+)\s*\}\s*,'
    r'\s*\{\s*(?P<ax>[-\d.eE+]+)\s*,\s*(?P<ay>[-\d.eE+]+)\s*,\s*(?P<az>[-\d.eE+]+)\s*\}\s*,'
    r'\s*\{\s*(?P<sx>[-\d.eE+]+)\s*,\s*(?P<sy>[-\d.eE+]+)\s*,\s*(?P<sz>[-\d.eE+]+)\s*\}\s*,'
    r'\s*\{\s*(?P<qx>[-\d.eE+]+)\s*,\s*(?P<qy>[-\d.eE+]+)\s*,\s*(?P<qz>[-\d.eE+]+)\s*,\s*(?P<qw>[-\d.eE+]+)\s*\}\s*,'
    r'\s*(?P<area>[-\d.eE+]+)\s*,\s*(?P<side>[-\d.eE+]+)\s*,\s*(?P<drag>[-\d.eE+]+)\s*,'
    r'\s*(?P<wave>[-\d.eE+]+)\s*,\s*(?P<vortex>[-\d.eE+]+)\s*,\s*(?P<control>[-\d.eE+]+)\s*,'
    r'\s*(?P<fold>true|false)\s*,\s*(?P<gear>true|false)\s*,\s*(?P<hook>true|false)\s*,'
    r'\s*(?P<oriented>true|false)\s*\}'
)


def load_components_from_inl(path: Path = AIRFRAME_INL) -> List[Comp]:
    """Parse CosmFA18DAirframe.inl so the Python mirror cannot drift from C++."""
    text = Path(path).read_text(encoding="utf-8")
    comps: List[Comp] = []
    for m in _LINE_RE.finditer(text):
        comps.append(Comp(
            name=m.group("name"), kind=m.group("kind"),
            center=(float(m.group("cx")), float(m.group("cy")), float(m.group("cz"))),
            aero_center=(float(m.group("ax")), float(m.group("ay")), float(m.group("az"))),
            size=(float(m.group("sx")), float(m.group("sy")), float(m.group("sz"))),
            quat=(float(m.group("qx")), float(m.group("qy")), float(m.group("qz")), float(m.group("qw"))),
            oriented=m.group("oriented") == "true",
            area=float(m.group("area")), side=float(m.group("side")),
            drag=float(m.group("drag")), wave=float(m.group("wave")),
            vortex=float(m.group("vortex")), control=float(m.group("control")),
            fold=m.group("fold") == "true", gear=m.group("gear") == "true",
            hook=m.group("hook") == "true",
        ))
    if len(comps) != 38:
        raise RuntimeError(f"expected 38 FA18D airframe components in {path}, parsed {len(comps)}")
    return comps


def fa18_components() -> List[Comp]:
    return load_components_from_inl()


@dataclass
class Controls:
    StabilatorL: float = 0.0
    StabilatorR: float = 0.0
    AileronL: float = 0.0
    AileronR: float = 0.0
    FlapL: float = 0.0
    FlapR: float = 0.0
    SlatL: float = 0.0
    SlatR: float = 0.0
    RudderL: float = 0.0
    RudderR: float = 0.0
    SpeedBrakeDeg: float = 0.0
    GearDeployment: float = 0.0
    HookDeployment: float = 0.0
    WingFoldDeg: float = 0.0


def table_lookup(xs, ys, x):
    if x <= xs[0]:
        return ys[0]
    if x >= xs[-1]:
        return ys[-1]
    hi = 1
    while hi < len(xs) - 1 and xs[hi] < x:
        hi += 1
    span = xs[hi] - xs[hi - 1]
    t = (x - xs[hi - 1]) / span if span > 1e-12 else 0.0
    return ys[hi - 1] + (ys[hi] - ys[hi - 1]) * t


def lift_mach_factor(m: float) -> float:
    M = [0.0, 0.6, 0.85, 1.0, 1.15, 1.4, 1.6, 2.0, 2.5, 3.0]
    L = [1.0, 1.02, 1.07, 1.15, 1.08, 0.86, 0.72, 0.52, 0.40, 0.33]
    return table_lookup(M, L, m)


def wave_shape(m: float) -> float:
    peak = math.exp(-((m - 1.05) / 0.17) ** 2) if m <= 1.05 else math.exp(-((m - 1.05) / 0.55) ** 2)
    return peak + 0.25 * min(max((m - 1.2) / 1.3, 0.0), 1.0)


def supersonic_flat_plate_k(m: float) -> float:
    return 0.25 * math.sqrt(max(m * m - 1.0, 0.0)) if m > 1.0 else 0.0


def aircraft_wing_cl(alpha: float, stall: float, cl_peak: float, cla: float, cl0: float = 0.0) -> float:
    a = abs(alpha)
    sgn = 1.0 if alpha >= 0.0 else -1.0
    linear = cla * alpha + cl0
    if a <= stall:
        local_peak = cl_peak + max(0.0, sgn * cl0)
        return min(max(linear, -local_peak), local_peak)
    cl_stall = min(max(cla * stall + cl0, -cl_peak), cl_peak)
    t = min(max((a - stall) / (7.0 * D2R), 0.0), 1.0)
    blend = t * t * (3.0 - 2.0 * t)
    return cl_stall + (1.05 * math.sin(2.0 * alpha) - cl_stall) * blend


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


def unit(v):
    n = float(np.linalg.norm(v))
    return v / n if n > 1e-12 else v


def aircraft_component_force(comps: List[Comp], D, Omega, Q: float, Speed: float, Mach: float,
                             controls: Optional[Controls] = None) -> Result:
    """Exact mirror of AircraftComponentForce() in CosmVesselAero.cpp."""
    if controls is None:
        controls = Controls()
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

    FoldDeg = min(max(controls.WingFoldDeg, 0.0), 93.0)
    FoldRad = FoldDeg * D2R
    FoldCos = max(math.cos(FoldRad), 0.02)
    FoldLock = 1.0 - min(max((FoldDeg - 2.0) / 10.0, 0.0), 1.0)
    GearDeploy = min(max(controls.GearDeployment, 0.0), 1.0)
    HookDeploy = min(max(controls.HookDeployment, 0.0), 1.0)
    FlapAvg = max(0.0, 0.5 * (controls.FlapL + controls.FlapR))
    SlatAvg = max(0.0, 0.5 * (controls.SlatL + controls.SlatR))
    HighLiftBonus = (0.25 * math.sin(min(max(FlapAvg / 45.0, 0.0), 1.0) * PI * 0.5)
                     + 0.20 * math.sin(min(max(SlatAvg / 19.0, 0.0), 1.0) * PI * 0.5))
    CLPeakEff = CLPeak + HighLiftBonus

    F = np.zeros(3)
    M = np.zeros(3)
    loads: List[Load] = []

    def record(c: Comp, cf: np.ndarray, aoa_deg: float, cl: float):
        nonlocal F, M
        F = F + cf
        R = np.asarray(c.aero_center, float) - CG
        M = M + np.cross(R, cf)
        loads.append(Load(c.name, c.kind, cf.copy(), np.asarray(c.aero_center, float), aoa_deg, cl))

    # ---------------- pass 1: wing lifting surfaces ----------------
    wing_evals = []
    for c in comps:
        if c.kind not in LIFTING_KINDS or c.area <= 0.0:
            continue
        R = np.asarray(c.aero_center, float) - CG
        V = D * Speed + np.cross(Omega, R)
        VLen = float(np.linalg.norm(V))
        Dl = V / VLen if VLen > 1e-6 else D
        Rloc = quat_rot_matrix(c.quat) if c.oriented else None
        Dl_loc = (Rloc.T @ Dl) if Rloc is not None else Dl
        Dp2i = Dl_loc[0] ** 2 + Dl_loc[2] ** 2
        Alphai = math.atan2(-Dl_loc[0], Dl_loc[2]) if Dp2i > 1e-8 else 0.0
        right = c.aero_center[1] >= 0.0
        delta_deg = 0.0
        is_control = False
        if c.kind == "Aileron":
            delta_deg = controls.AileronR if right else controls.AileronL
            is_control = True
        elif c.kind == "Flap":
            delta_deg = controls.FlapR if right else controls.FlapL
            is_control = True
        elif c.kind == "Slat":
            delta_deg = controls.SlatR if right else controls.SlatL
            is_control = True
        fold_factor = FoldCos if (c.fold and FoldDeg > 0.5) else 1.0
        if c.fold and is_control and FoldDeg > 0.5:
            delta_deg *= FoldLock
        area_eff = c.area * fold_factor
        delta_rad = delta_deg * D2R
        cl0 = c.control * delta_rad
        cl = aircraft_wing_cl(Alphai, Stall, CLPeakEff, LIFT_SLOPE * MachF * Dp2i, cl0)
        wing_evals.append(dict(comp=c, Dl=Dl, Rloc=Rloc, alpha=Alphai, Dp2=Dp2i, area=area_eff,
                               delta_rad=delta_rad, fold_factor=fold_factor, cl=cl))

    wing_area_used = sum(e["area"] for e in wing_evals)
    wing_lift_sum = sum(e["area"] * e["cl"] for e in wing_evals)
    wing_cl_avg = wing_lift_sum / wing_area_used if wing_area_used > 1e-9 else 0.0
    sub_k = max(INDUCED_FACTOR, 0.0) / (PI * AR * 0.85)
    cdi = wing_cl_avg * wing_cl_avg * max(sub_k, supersonic_flat_plate_k(Mach))

    for e in wing_evals:
        c: Comp = e["comp"]
        Dl = e["Dl"]
        Alphai = e["alpha"]
        Dp2i = e["Dp2"]
        area_eff = e["area"]
        delta_rad = e["delta_rad"]
        fold_factor = e["fold_factor"]
        sin_d = math.sin(abs(delta_rad))
        if c.kind == "Flap":
            extra_drag = 0.055 * sin_d * sin_d + 0.010 * sin_d
        elif c.kind == "Aileron":
            extra_drag = 0.008 * sin_d * sin_d
        elif c.kind == "Slat":
            extra_drag = 0.015 * sin_d * sin_d
        else:
            extra_drag = 0.0
        fold_drag = (c.area * (1.0 - fold_factor) * 0.30 * math.sin(FoldRad) ** 2
                     if (c.fold and FoldDeg > 0.5) else 0.0)
        stall_frac = min(max((abs(Alphai) - 0.55 * Stall) / (0.75 * Stall), 0.0), 1.0)
        cd_sep = 0.45 * math.sin(Alphai) ** 2 * stall_frac
        lift_dir = np.array([math.cos(Alphai), 0.0, math.sin(Alphai)])
        if e["Rloc"] is not None:
            lift_dir = e["Rloc"] @ lift_dir
        Fi = (lift_dir * (Q * Dp2i * area_eff * e["cl"])
              - Dl * (Q * area_eff * (cdi + cd_sep + extra_drag))
              - Dl * (Q * (max(c.drag, 0.0) * fold_factor
                           + max(c.wave, 0.0) * Wave * fold_factor + fold_drag)))
        record(c, Fi, Alphai * R2D, e["cl"])
        M[1] += 0.012 * (Q * Dp2i) * area_eff * MAC * (1.0 + 0.5 * math.sin(Alphai) ** 2)
        M[1] -= Q * area_eff * MAC * MAC * max(PITCH_DAMPING, 0.0) * Omega[1] / (2.0 * max(Speed, 1.0))
        M[2] -= Q * area_eff * Span * Span / (2.0 * max(Speed, 1.0)) * max(ROLL_DAMPING, 0.0) * Omega[2]

    # ---------------- pass 2: stabilators, rudders, fins, LERX, brake, bodies ----------------
    for c in comps:
        if c.kind in LIFTING_KINDS:
            continue
        R = np.asarray(c.aero_center, float) - CG
        V = D * Speed + np.cross(Omega, R)
        V2 = float(V @ V)
        Ratio = V2 / V2Ref
        Dl = V / math.sqrt(V2) if V2 > 1e-8 else D
        if c.kind == "Stabilator":
            if c.area <= 0.0 or TAIL_LIFT_SLOPE <= 0.0 or V2 <= 1e-4 or Speed <= 0.05:
                continue
            Rloc = quat_rot_matrix(c.quat) if c.oriented else None
            Dl_loc = (Rloc.T @ Dl) if Rloc is not None else Dl
            AlphaT = math.atan2(-Dl_loc[0], max(Dl_loc[2], 0.05))
            Eps = min(max(DOWNWASH, 0.0), 1.0) * Alpha
            right = c.aero_center[1] >= 0.0
            defl = (controls.StabilatorR if right else controls.StabilatorL) * D2R
            # F/A-18D real-geometry stabilator cap 1.05 (high-alpha nose-down recovery).
            clt = 1.05 * math.tanh(TAIL_LIFT_SLOPE * MachF * (AlphaT - Eps + defl) / 1.05)
            Qt = Q * Ratio
            lift_ang = AlphaT + defl
            lift_dir_t = np.array([math.cos(lift_ang), 0.0, math.sin(lift_ang)])
            if Rloc is not None:
                lift_dir_t = Rloc @ lift_dir_t
            tail_k = max(0.9 / (PI * 4.0 * 0.8), supersonic_flat_plate_k(Mach))
            cdt = 0.010 + tail_k * clt * clt + 0.020 * math.sin(defl) ** 2
            Ft = (lift_dir_t * (Qt * c.area * clt)
                  - Dl * (Qt * (c.area * cdt + max(c.wave, 0.0) * Wave)))
            record(c, Ft, AlphaT * R2D, clt)
        elif c.kind == "VerticalTail":
            if c.area <= 0.0 or VERT_LIFT_SLOPE <= 0.0 or V2 <= 1e-4 or Speed <= 0.05:
                continue
            BetaV = math.asin(min(max(Dl[1], -1.0), 1.0))
            clv = min(max(-VERT_LIFT_SLOPE * MachF * BetaV, -1.0), 1.0)
            Fv = (np.array([0.0, Q * Ratio * c.area * clv, 0.0])
                  - Dl * (Q * Ratio * (max(c.drag, 0.0) + max(c.wave, 0.0) * Wave)))
            record(c, Fv, BetaV * R2D, clv)
        elif c.kind == "Rudder":
            if c.area <= 0.0 or V2 <= 1e-4 or Speed <= 0.05:
                continue
            right = c.aero_center[1] >= 0.0
            defl = (controls.RudderR if right else controls.RudderL) * D2R
            BetaV = math.asin(min(max(Dl[1], -1.0), 1.0))
            CE = c.control if c.control > 0.0 else max(VERT_LIFT_SLOPE, 0.0) * 0.7
            clv = min(max(-VERT_LIFT_SLOPE * MachF * BetaV + CE * defl, -1.2), 1.2)
            extra = 0.020 * math.sin(defl) ** 2
            Fv = (np.array([0.0, Q * Ratio * c.area * clv, 0.0])
                  - Dl * (Q * Ratio * (c.area * extra + max(c.drag, 0.0) + max(c.wave, 0.0) * Wave)))
            record(c, Fv, BetaV * R2D, clv)
        elif c.kind == "LERX":
            AlphaL = math.atan2(-Dl[0], max(Dl[2], 0.05))
            AlphaDeg = AlphaL * R2D
            Sa, Ca = math.sin(AlphaL), math.cos(AlphaL)
            Kv = max(c.vortex, 0.0)
            # LERX vortex breakdown over |AoA| 22..34 deg (smoothstep) on the
            # F/A-18D real-geometry path; lift is odd in alpha.
            breakdown = 1.0
            abs_deg = abs(AlphaDeg)
            if abs_deg > 22.0:
                t = min(max((abs_deg - 22.0) / 12.0, 0.0), 1.0)
                breakdown = 1.0 - t * t * (3.0 - 2.0 * t)
            Ff = np.zeros(3)
            cl_lex = 0.0
            if c.area > 0.0 and Kv > 0.0 and abs(AlphaL) < 60.0 * D2R:
                cl_lex = Kv * Sa * abs(Sa) * Ca * breakdown
                Ff[0] += Q * Ratio * c.area * cl_lex
                Ff -= Dl * (Q * Ratio * c.area * Kv * abs(Sa) * Sa * Sa * breakdown)
            Ff -= Dl * (Q * Ratio * (max(c.drag, 0.0) + max(c.wave, 0.0) * Wave))
            record(c, Ff, AlphaDeg, cl_lex)
        elif c.kind == "SpeedBrake":
            defl = min(max(controls.SpeedBrakeDeg, 0.0), 60.0) * D2R
            Ff = -Dl * (Q * (max(c.drag, 0.0) + max(c.wave, 0.0) * Wave))
            if c.area > 0.0 and defl > 1e-4:
                sd = math.sin(defl)
                cd_panel = 0.08 * sd + 1.15 * sd * sd
                cl_panel = 0.30 * math.sin(2.0 * defl) * min(max(-Dl[2], 0.0), 1.0)
                Ff += (-Dl * (Q * Ratio * c.area * cd_panel)
                       + np.array([Q * Ratio * c.area * cl_panel, 0.0, 0.0]))
            record(c, Ff, math.asin(min(max(Dl[1], -1.0), 1.0)) * R2D, 0.0)
        else:
            eff = 1.0
            if c.gear:
                eff *= GearDeploy
            if c.hook:
                eff *= HookDeploy
            if c.fold and FoldDeg > 0.5:
                eff *= FoldCos
            Ff = np.zeros(3)
            Beta = math.asin(min(max(Dl[1], -1.0), 1.0))
            if c.side > 0.0 and eff > 0.0:
                Ff[1] += -Q * Ratio * (c.side * 0.6 * eff) * abs(math.sin(Beta)) * math.sin(Beta)
                Ff -= Dl * (Q * Ratio * c.side * 0.30 * eff * abs(Dl[1]) ** 3)
            Ff -= Dl * (Q * Ratio * eff * (max(c.drag, 0.0) + max(c.wave, 0.0) * Wave))
            record(c, Ff, Beta * R2D, 0.0)

    return Result(F, M, loads)


def solve_condition(mach: float, aoa_deg: float, beta_deg: float = 0.0,
                    rho: float = 1.225, sound: float = 340.3,
                    omega=(0.0, 0.0, 0.0), controls: Optional[Controls] = None,
                    comps: Optional[List[Comp]] = None, max_force_n: Optional[float] = None) -> Dict:
    """Evaluate the FA18D aircraft part like CosmVesselAero::SolveParts."""
    if comps is None:
        comps = fa18_components()
    if controls is None:
        controls = Controls()
    A = aoa_deg * D2R
    B = beta_deg * D2R
    Dir = np.array([-math.sin(A) * math.cos(B), math.sin(B), math.cos(A) * math.cos(B)])
    speed = mach * sound
    Q = 0.5 * rho * speed * speed
    res = aircraft_component_force(comps, Dir, np.array(omega, float), Q, speed, mach, controls)
    raw_f = res.force.copy()
    torque = res.moment.copy()
    loads = res.loads
    scale = 1.0
    limited = False
    if max_force_n is not None and max_force_n > 0.0:
        mag = float(np.linalg.norm(raw_f))
        if mag > max_force_n:
            scale = max_force_n / mag
            limited = True
            torque = torque * scale
            loads = [Load(l.name, l.kind, l.force * scale, l.point, l.aoa_deg, l.cl) for l in loads]
    F = raw_f * scale
    drag_dir = -Dir
    drag = float(F @ drag_dir)
    drag_force = drag_dir * drag
    lift_force = F - drag_force
    lift = float(np.linalg.norm(lift_force))
    lift_proj = float(np.dot(F, np.array([math.cos(A), 0.0, math.sin(A)])))
    return {
        "mach": mach, "aoa_deg": aoa_deg, "beta_deg": beta_deg,
        "rho": rho, "sound": sound, "speed": speed, "Q": Q, "Dir": Dir,
        "F": F, "M": torque, "drag": drag, "lift": lift, "lift_proj": lift_proj,
        "lift_force": lift_force, "drag_force": drag_force,
        "CL": lift / (Q * REF_AREA), "CL_proj": lift_proj / (Q * REF_AREA),
        "CD": drag / (Q * REF_AREA), "Cm": torque[1] / (Q * REF_AREA * REF_MAC),
        "CY": F[1] / (Q * REF_AREA), "Cn": torque[0] / (Q * REF_AREA * REF_MAC),
        "loads": loads, "limited": limited, "scale": scale,
    }


def static_margin_at(mach: float, rho: float = 1.225, sound: float = 340.3, base_aoa: float = 4.0) -> float:
    """Mirror FFA18DRig::StaticMarginAt: 1 deg pitching probe at 4/5 deg."""
    A = solve_condition(mach, base_aoa, 0.0, rho, sound)
    B = solve_condition(mach, base_aoa + 1.0, 0.0, rho, sound)
    da = D2R
    dL = (B["lift_proj"] - A["lift_proj"]) / da
    dM = (B["M"][1] - A["M"][1]) / da
    return (-dM / dL) / REF_MAC if dL > 1.0 else -1.0


if __name__ == "__main__":
    comps = fa18_components()
    print(f"components={len(comps)}")

    def drag_coeff(m, rho=1.225, sound=340.3):
        r = solve_condition(m, 2.0, 0.0, rho, sound)
        return r["CD"]

    print("zero-lift Cd M0.3:", solve_condition(0.3, 0.0)["CD"])
    print("Cd M0.3/M1.05/M1.6:", [round(drag_coeff(m), 5) for m in (0.3, 1.05, 1.6)])
    print("static margins:", {m: round(static_margin_at(m), 4) for m in (0.3, 0.8, 1.6)})
    # AeroLab check: 5 km M0.8 6 deg.  Foundry-1 sea-level rho=1.41229 at datum 1201 m?
    # Use same values as Aero Lab test body (see AeroLab source): report here from atmo_ref.
    try:
        import atmo_ref
        air = atmo_ref.sample_air(1201.0 + 5000.0)
        r = solve_condition(0.8, 6.0, 0.0, air["density"], air["sound"])
        print("5 km M0.8 6deg:", {k: round(r[k], 4) for k in ("Q", "CL", "CD", "Cm")})
    except Exception as exc:  # pragma: no cover
        print("atmo check skipped:", exc)
