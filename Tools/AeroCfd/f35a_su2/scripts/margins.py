"""Replicate CosmVesselAero::StaticMargin for the F-35A model and evaluate."""
import math, sys, os
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import model_ref as mr
from atmo_ref import sample_air

UP = np.array([1.0, 0.0, 0.0])      # body +X up
FWD = np.array([0.0, 0.0, 1.0])     # body +Z nose
RIGHT = np.array([0.0, 1.0, 0.0])


def solve_dir(D, mach, rho, sound, comps=None):
    speed = mach * sound
    Q = 0.5 * rho * speed * speed
    if comps is None:
        comps = mr.f35_components()
    res = mr.aircraft_component_force(comps, D, np.zeros(3), Q, speed, mach)
    drag_dir = -D
    dragN = float(res.force @ drag_dir)
    lift = res.force - drag_dir * dragN
    return res.force, res.moment, lift


def static_margin(axis, mach=0.6, rho=1.225, sound=340.0, comps=None):
    """Mirror CosmVesselAero::StaticMargin with Flow.Density=1, Sound normalized."""
    # In C++ Flow.Density=1, SoundSpeed=1, Speed=Mach; forces scale linearly with
    # rho*V^2*S; margin is scale invariant, so use rho=1.225, sound=340.
    ang = 2.0 * mr.D2R
    along = FWD * math.cos(ang)
    across = axis * math.sin(ang)
    Fp, Mp, Lp = solve_dir((along + across) / np.linalg.norm(along + across), mach, rho, sound, comps)
    Fm, Mm, Lm = solve_dir((along - across) / np.linalg.norm(along - across), mach, rho, sound, comps)
    transverse = axis * math.cos(ang)
    axial = FWD * math.sin(ang)
    slope = float(Lp @ (transverse - axial) - Lm @ (transverse + axial))
    if slope >= -1e-9:
        return None
    DT = Mp - Mm
    axis_cross = np.cross(FWD, axis)
    return -float(DT @ axis_cross) / (slope * mr.REF_MAC)


if __name__ == "__main__":
    for mach in (0.6, 0.8, 0.3):
        rho, sound = (1.225, 340.0) if mach != 0.8 else (sample_air(1201 + 11000)["density"], sample_air(1201 + 11000)["sound"])
        if mach == 0.3:
            rho, sound = sample_air(1201)["density"], sample_air(1201)["sound"]
        p = static_margin(UP, mach, rho, sound)
        y = static_margin(RIGHT, mach, rho, sound)
        print(f"M{mach}: pitch margin {p:.4f} MAC, yaw margin {y:.4f} MAC")
