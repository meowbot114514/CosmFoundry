"""Shared geometry helpers: F-35A component boxes in the SU2 frame.

Body part frame (+X up, +Y right span, +Z nose) -> SU2 frame
    x_s = -z_b   (streamwise; nose at negative x, flow travels +x)
    y_s =  y_b   (span, right positive)
    z_s =  x_b   (up)
This is a proper rotation (det = +1), so SU2's standard AoA sign (positive
AoA -> lift +z) matches the game's positive AoA -> lift +X_body.
"""
from __future__ import annotations

import math
import numpy as np

import model_ref as mr

# Rotation matrix body -> SU2
A_BODY_TO_SU2 = np.array([
    [0.0, 0.0, -1.0],
    [0.0, 1.0, 0.0],
    [1.0, 0.0, 0.0],
])


def quat_rot_matrix(q):
    x, y, z, w = q
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


def comp_to_su2(comp: mr.Comp):
    """Return (center_su2, R_su2_from_local, size)."""
    R_body = quat_rot_matrix(comp.quat)
    R = A_BODY_TO_SU2 @ R_body
    c = A_BODY_TO_SU2 @ np.array(comp.center, float)
    return c, R, np.array(comp.size, float)


def comp_corners_su2(comp: mr.Comp):
    c, R, s = comp_to_su2(comp)
    pts = []
    for sx in (-0.5, 0.5):
        for sy in (-0.5, 0.5):
            for sz in (-0.5, 0.5):
                pts.append(c + R @ (s * np.array([sx, sy, sz])))
    return np.array(pts)


def game_force_to_su2(f_body):
    """Body force vector (X up, Y right, Z nose) -> SU2 (x=-z, y=y, z=x)."""
    f = np.asarray(f_body, float)
    return A_BODY_TO_SU2 @ f


if __name__ == "__main__":
    comps = mr.f35_components()
    for c in comps:
        c_su2, R, s = comp_to_su2(c)
        pts = comp_corners_su2(c)
        lo = pts.min(axis=0)
        hi = pts.max(axis=0)
        print(f"{c.name:14s} kind={c.kind:12s} center_su2=({c_su2[0]:7.3f},{c_su2[1]:7.3f},{c_su2[2]:7.3f}) "
              f"size=({s[0]:.2f},{s[1]:.2f},{s[2]:.2f}) bbox x[{lo[0]:.2f},{hi[0]:.2f}] y[{lo[1]:.2f},{hi[1]:.2f}] z[{lo[2]:.2f},{hi[2]:.2f}]")
