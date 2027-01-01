"""Shared geometry helpers: F/A-18D real component OBBs in the SU2 frame.

Body part frame (+X up, +Y right span, +Z nose) -> SU2 frame
    x_s = -z_b (streamwise; nose at negative x, flow travels +x)
    y_s =  y_b (span, right positive)
    z_s =  x_b (up)
The transformation is a proper rotation (det = +1), so SU2's standard AoA sign
(positive AoA -> lift +z) matches the game's positive AoA (lift +X_body).

Component geometry: FCosmAirframeComponent.CenterM / SizeM / Orientation now
carry the real source-mesh OBB (SizeM in the component local normal/span/chord
frame).  AeroCenterM is kept separately as the force-application point.
"""
from __future__ import annotations

import numpy as np

import model_ref as mr

A_BODY_TO_SU2 = np.array([
    [0.0, 0.0, -1.0],
    [0.0, 1.0, 0.0],
    [1.0, 0.0, 0.0],
])
CG_SU2 = A_BODY_TO_SU2 @ mr.CG


def comp_center_su2(comp: mr.Comp) -> np.ndarray:
    """Real OBB centre relative to CG in the SU2 frame."""
    return A_BODY_TO_SU2 @ np.asarray(comp.center, float) - CG_SU2


def comp_rot_su2(comp: mr.Comp) -> np.ndarray:
    """Rotation from the component local (normal,span,chord) frame to SU2 axes."""
    return A_BODY_TO_SU2 @ mr.quat_rot_matrix(comp.quat)


def comp_half_local(comp: mr.Comp) -> np.ndarray:
    """Half extents in the component local (X normal, Y span, Z chord) frame."""
    return np.asarray(comp.size, float) * 0.5


def comp_corners_su2(comp: mr.Comp, rel_cg: bool = True) -> np.ndarray:
    c = comp_center_su2(comp) if rel_cg else A_BODY_TO_SU2 @ np.asarray(comp.center, float)
    h = comp_half_local(comp)
    R = comp_rot_su2(comp)
    local = np.array([[sx * h[0], sy * h[1], sz * h[2]]
                      for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)])
    return c + local @ R.T


if __name__ == "__main__":
    for c in mr.fa18_components():
        p = comp_corners_su2(c, rel_cg=False)
        print(f"{c.name:16s} kind={c.kind:12s} center_su2=({p[:,0].mean():7.3f},"
              f"{p[:,1].mean():7.3f},{p[:,2].mean():7.3f}) size=({c.size[0]:.2f},{c.size[1]:.2f},{c.size[2]:.2f}) "
              f"oriented={c.oriented}")
