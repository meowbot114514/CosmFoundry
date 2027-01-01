"""Build a body-fitted SU2 mesh around F/A-18D aero component boxes with gmsh 5.

The geometry is the FCosmAirframeComponent box table from
CosmFA18DAirframe.inl (axis-aligned boxes in the body frame, +X up, +Y right
span, +Z nose).  Coordinates written to SU2 are centred on the aircraft CG,
nose towards -x, up towards +z, span along y, so SU2's freestream (+x) and
positive AoA (lift +z) match the game's positive AoA (lift +X body).

By default only the 28 external airframe boxes are solid walls
(`--components airframe`); `airframe_pylons` adds the 7 pylon boxes and
`all` adds the SpeedBrake box.  LandingGear and ArrestingHook are virtual
drag-area boxes (no clean-configuration wall) and are never meshed.

The fluid domain is the far-field sphere minus each box, cut sequentially in
OpenCASCADE.  This avoids fusing disconnected/floating boxes into a fragile
compound and still produces the exact complement of the union of the boxes.
"""
from __future__ import annotations

import argparse
import math
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import geom
import model_ref as mr

import gmsh

PRESETS = {
    "airframe": mr.EXTERNAL_MOLD_LINE,
    "airframe_pylons": mr.EXTERNAL_MOLD_LINE + mr.PYLONS,
    "pylons": mr.PYLONS,
    "wing": ["WingInnerL", "WingInnerR", "WingOuterL", "WingOuterR"],
    "wing_inner": ["WingInnerL", "WingInnerR"],
    "wing_outer": ["WingOuterL", "WingOuterR"],
    "stab": ["StabilatorL", "StabilatorR"],
    "vtail": ["VerticalTailL", "VerticalTailR", "RudderL", "RudderR"],
    "fuselage": ["FuselageNose", "FuselageCockpit", "FuselageCenter", "FuselageAft",
                 "NozzleL", "NozzleR", "IntakeL", "IntakeR", "LEXL", "LEXR"],
    "controls": ["FlapL", "FlapR", "AileronL", "AileronR", "SlatInnerL", "SlatInnerR",
                 "SlatOuterL", "SlatOuterR"],
}


def select_components(spec: str, half: bool, mirror_centerline: bool = True):
    all_comps = mr.fa18_components()
    if spec == "all":
        names = [c.name for c in all_comps if not (c.gear or c.hook)]
    elif spec in PRESETS:
        names = list(PRESETS[spec])
    else:
        names = [s.strip() for s in spec.split(",") if s.strip()]
    wanted = set(names)
    unknown = sorted(wanted - {c.name for c in all_comps})
    if unknown:
        raise RuntimeError(f"unknown components: {unknown}")
    comps = [c for c in all_comps if c.name in wanted]
    if half:
        # Keep the right-hand side and centerline boxes (center y = 0).  A
        # centerline box is clipped by the half-space cut.  Off-center boxes on
        # the left are discarded: NozzleL/R overlap the centerline by 1 cm, so
        # "touches y=0" would otherwise include a ghost slice of the left nozzle.
        comps = [c for c in comps if c.center[1] >= 0.0]
    return comps


def axis_angle_from_matrix(R):
    c = max(-1.0, min(1.0, (float(np.trace(R)) - 1.0) * 0.5))
    ang = math.acos(c)
    if ang < 1e-10:
        return (0.0, 0.0, 1.0), 0.0
    ax = np.array([R[2, 1] - R[1, 2], R[0, 2] - R[2, 0], R[1, 0] - R[0, 1]], float)
    n = np.linalg.norm(ax)
    if n < 1e-10:
        return (0.0, 0.0, 1.0), 0.0
    return tuple(ax / n), ang


def box_classifier(comps):
    data = []
    for c in comps:
        data.append({"name": c.name, "center": geom.comp_center_su2(c),
                     "R": geom.comp_rot_su2(c), "half": geom.comp_half_local(c)})
    return data


def classify_points(pts_su2, boxes, tol=5e-3):
    """Return the oriented box whose face contains each wall triangle centroid."""
    names = []
    for pb in pts_su2:
        best = None
        best_score = 1e9
        for b in boxes:
            loc = (pb - b["center"]) @ b["R"]  # R^T (pb - c)
            r = np.abs(loc) - b["half"]
            if np.max(r) > tol or np.any(r > tol):
                continue
            score = float(np.sum(np.abs(r)))
            if score < best_score:
                best_score = score
                best = b["name"]
        names.append(best)
    return names


def write_su2(path, nodes, tets, btri, bmarkers, markers):
    n_nodes = len(nodes)
    n_elem = len(tets)
    with open(path, "w") as f:
        f.write("NDIME= 3\n")
        f.write(f"NELEM= {n_elem}\n")
        for eid, t in enumerate(tets):
            f.write(f"10 {t[0]} {t[1]} {t[2]} {t[3]} {eid}\n")
        f.write(f"NPOIN= {n_nodes}\n")
        for i, p in enumerate(nodes):
            f.write(f"{p[0]:.12g} {p[1]:.12g} {p[2]:.12g} {i}\n")
        f.write(f"NMARK= {len(markers)}\n")
        for mi, mname in enumerate(markers):
            sel = np.where(bmarkers == mi)[0]
            f.write(f"MARKER_TAG= {mname}\n")
            f.write(f"MARKER_ELEMS= {len(sel)}\n")
            for bi in sel:
                tri = btri[bi]
                f.write(f"5 {tri[0]} {tri[1]} {tri[2]}\n")
    return n_elem


def build_fluid(occ, comps, R_sphere: float, half: bool, cut_mode: str = "sequential"):
    """Return fluid volume tag(s); sphere minus all boxes, optionally half."""
    box_tags = []
    for c in comps:
        c_su2 = geom.comp_center_su2(c)
        h = geom.comp_half_local(c)
        R = geom.comp_rot_su2(c)
        t = occ.addBox(-h[0], -h[1], -h[2], 2.0 * h[0], 2.0 * h[1], 2.0 * h[2])
        axis, ang = axis_angle_from_matrix(R)
        if ang > 1e-9:
            occ.rotate([(3, t)], 0.0, 0.0, 0.0, axis[0], axis[1], axis[2], ang)
        occ.translate([(3, t)], c_su2[0], c_su2[1], c_su2[2])
        box_tags.append((3, t))
    sphere = occ.addSphere(0.0, 0.0, 0.0, R_sphere)
    fluid = (3, sphere)
    t0 = time.time()
    if cut_mode == "fuse":
        fused = [box_tags[0]]
        for tool in box_tags[1:]:
            out, _ = occ.fuse(fused, [tool], removeObject=True, removeTool=True)
            fused = list(out)
        out, _ = occ.cut([fluid], fused, removeObject=True, removeTool=True)
        vols = [t for d, t in out if d == 3]
    else:
        vols = [sphere]
        for tool in box_tags:
            out, _ = occ.cut([(3, vols[0])], [tool], removeObject=True, removeTool=True)
            vols = [t for d, t in out if d == 3]
            if len(vols) != 1:
                raise RuntimeError(f"sequential cut produced {len(vols)} fluid volumes after {tool}")
    print(f"cut {len(box_tags)} boxes ({cut_mode}) in {time.time()-t0:.1f}s -> {len(vols)} fluid volume(s)", flush=True)
    if len(vols) != 1:
        raise RuntimeError(f"expected 1 fluid volume before half cut, got {len(vols)}")
    if half:
        big = 4.0 * R_sphere
        neg = occ.addBox(-big, -big, -big, 2.0 * big, big, 2.0 * big)
        out, _ = occ.cut([(3, vols[0])], [(3, neg)], removeObject=True, removeTool=True)
        vols = [t for d, t in out if d == 3]
        print(f"half-space cut -> {len(vols)} fluid volume(s)", flush=True)
        if len(vols) != 1:
            raise RuntimeError(f"expected 1 half fluid volume, got {len(vols)}")
    occ.synchronize()
    return [vols[0]], box_tags


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--components", default="airframe")
    ap.add_argument("--out", required=True)
    ap.add_argument("--hwall", type=float, default=0.20)
    ap.add_argument("--hfar", type=float, default=12.0)
    ap.add_argument("--R", type=float, default=60.0)
    ap.add_argument("--dmin", type=float, default=0.30)
    ap.add_argument("--dmax", type=float, default=8.0)
    ap.add_argument("--nthreads", type=int, default=16)
    ap.add_argument("--half", action="store_true")
    ap.add_argument("--sigmoid", action="store_true")
    ap.add_argument("--cut-mode", choices=("sequential", "fuse"), default="sequential")
    ap.add_argument("--classify-tol", type=float, default=5e-3)
    args = ap.parse_args()

    all_comps = mr.fa18_components()
    comps = select_components(args.components, args.half)
    print(f"components ({len(comps)}):", [c.name for c in comps], "half" if args.half else "full", flush=True)

    gmsh.initialize()
    gmsh.option.setNumber("General.Terminal", 1)
    gmsh.option.setNumber("General.NumThreads", args.nthreads)
    gmsh.model.add("fa18d")
    occ = gmsh.model.occ
    fluid, _ = build_fluid(occ, comps, args.R, args.half, args.cut_mode)
    fluid_tag = fluid[0]

    # classify boundary surfaces into wall / farfield / symmetry by bounding box
    rmax_ac = 0.0
    for c in comps:
        pts = geom.comp_corners_su2(c)
        rmax_ac = max(rmax_ac, float(np.linalg.norm(pts, axis=1).max()))
    surfs = gmsh.model.getBoundary([(3, fluid_tag)], oriented=False, recursive=False)
    wall_surfs, far_surfs = [], []
    for d, s in surfs:
        bb = gmsh.model.getBoundingBox(d, s)
        rb = max(math.sqrt(x * x + y * y + z * z)
                 for x in (bb[0], bb[3]) for y in (bb[1], bb[4]) for z in (bb[2], bb[5]))
        if rb > 1.5 * max(rmax_ac, 1.0):
            far_surfs.append((d, s))
        else:
            wall_surfs.append((d, s))
    print(f"rmax_ac={rmax_ac:.2f} boundary surfaces={len(surfs)} wall={len(wall_surfs)} far={len(far_surfs)}", flush=True)
    if not wall_surfs or not far_surfs:
        raise RuntimeError("missing wall or farfield surfaces")

    f1 = gmsh.model.mesh.field.add("Distance")
    gmsh.model.mesh.field.setNumbers(f1, "SurfacesList", [s for _, s in wall_surfs])
    gmsh.model.mesh.field.setNumber(f1, "Sampling", 60)
    f2 = gmsh.model.mesh.field.add("Threshold")
    gmsh.model.mesh.field.setNumber(f2, "InField", f1)
    gmsh.model.mesh.field.setNumber(f2, "SizeMin", args.hwall)
    gmsh.model.mesh.field.setNumber(f2, "SizeMax", args.hfar)
    gmsh.model.mesh.field.setNumber(f2, "DistMin", args.dmin)
    gmsh.model.mesh.field.setNumber(f2, "DistMax", args.dmax)
    if args.sigmoid:
        gmsh.model.mesh.field.setNumber(f2, "Sigmoid", 1)
    gmsh.model.mesh.field.setAsBackgroundMesh(f2)

    gmsh.option.setNumber("Mesh.MeshSizeExtendFromBoundary", 0)
    gmsh.option.setNumber("Mesh.MeshSizeFromPoints", 0)
    gmsh.option.setNumber("Mesh.MeshSizeFromCurvature", 0)
    gmsh.option.setNumber("Mesh.Algorithm", 6)
    gmsh.option.setNumber("Mesh.Algorithm3D", 10)
    gmsh.option.setNumber("Mesh.MeshSizeMax", args.hfar)
    gmsh.option.setNumber("Mesh.MeshSizeMin", args.hwall * 0.5)

    t0 = time.time()
    gmsh.model.mesh.generate(3)
    print(f"mesh generated in {time.time()-t0:.1f}s", flush=True)

    nodeTags, coords, _ = gmsh.model.mesh.getNodes()
    nodeTags = np.asarray(nodeTags, dtype=np.int64)
    coords = np.asarray(coords, dtype=float).reshape(-1, 3)
    if len(nodeTags) and int(nodeTags.min()) == 1 and int(nodeTags.max()) == len(nodeTags):
        nodes = np.zeros((len(nodeTags), 3), dtype=float)
        nodes[nodeTags - 1] = coords

        def remap(arr):
            return np.asarray(arr, dtype=np.int64) - 1
    else:
        tag_to_idx = {int(t): i for i, t in enumerate(nodeTags)}
        nodes = coords

        def remap(arr):
            return np.vectorize(lambda t: tag_to_idx[int(t)], otypes=[np.int64])(arr)

    etypes, etags, enodes = gmsh.model.mesh.getElements(3, fluid_tag)
    tets = []
    for et, en in zip(etypes, enodes):
        if int(et) != 4:
            continue
        tets.append(np.asarray(en, dtype=np.int64).reshape(-1, 4))
    tets = np.vstack(tets) if tets else np.zeros((0, 4), dtype=np.int64)
    tets_idx = remap(tets)

    boxes = box_classifier(comps)
    markers = []
    marker_tris = []
    btri_list, bmark_list = [], []
    ambiguous = 0
    unmatched = 0
    unmatched_pts = []
    sym_tris = 0
    far_tris_n = 0
    for d, s in surfs:
        etypes, etags, enodes = gmsh.model.mesh.getElements(2, s)
        tris = []
        for et, en in zip(etypes, enodes):
            if int(et) != 2:
                continue
            tris.append(np.asarray(en, dtype=np.int64).reshape(-1, 3))
        if not tris:
            continue
        tris_idx = remap(np.vstack(tris))
        v = nodes[tris_idx]
        cent = v.mean(axis=1)
        radii = np.linalg.norm(v, axis=2)
        on_sphere = np.all(np.abs(radii - args.R) < 0.01 * args.R, axis=1)
        on_sym = np.all(np.abs(v[:, :, 1]) < 1e-3, axis=1) if args.half else np.zeros(len(tris_idx), bool)
        wall_mask = ~(on_sphere | on_sym)
        wall_idx = np.where(wall_mask)[0]
        if len(wall_idx):
            names = classify_points(cent[wall_idx], boxes, args.classify_tol)
            for k, nm in zip(wall_idx, names):
                if nm is None:
                    unmatched += 1
                    if len(unmatched_pts) < 8:
                        unmatched_pts.append(cent[k].round(3).tolist())
                    continue
                if nm not in markers:
                    markers.append(nm)
                btri_list.append(tris_idx[k])
                bmark_list.append(markers.index(nm))
                marker_tris.append((nm, tris_idx[k], v[k]))
        if on_sym.any():
            if "symmetry" not in markers:
                markers.append("symmetry")
            for k in np.where(on_sym)[0]:
                btri_list.append(tris_idx[k])
                bmark_list.append(markers.index("symmetry"))
                marker_tris.append(("symmetry", tris_idx[k], v[k]))
            sym_tris += int(on_sym.sum())
        if on_sphere.any():
            if "farfield" not in markers:
                markers.append("farfield")
            for k in np.where(on_sphere)[0]:
                btri_list.append(tris_idx[k])
                bmark_list.append(markers.index("farfield"))
                marker_tris.append(("farfield", tris_idx[k], v[k]))
            far_tris_n += int(on_sphere.sum())

    btri = np.asarray(btri_list, dtype=np.int64)
    bmarkers = np.asarray(bmark_list, dtype=np.int64)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    write_su2(args.out, nodes, tets_idx, btri, bmarkers, markers)
    print(f"nodes={len(nodes)} tets={len(tets_idx)} btri={len(btri)} markers={len(markers)} "
          f"unmatched={unmatched} sym_tris={sym_tris} far_tris={far_tris_n} -> {args.out}", flush=True)
    if unmatched_pts:
        print("unmatched sample:", unmatched_pts, flush=True)
    base = os.path.splitext(args.out)[0]
    with open(base + ".meta.txt", "w") as f:
        f.write(f"components={','.join(c.name for c in comps)}\n")
        f.write(f"nodes={len(nodes)}\ntets={len(tets_idx)}\nR={args.R}\nhwall={args.hwall}\nhfar={args.hfar}\n")
        f.write(f"dmin={args.dmin}\ndmax={args.dmax}\n")
        f.write(f"half={int(args.half)}\n")
        f.write(f"markers={','.join(markers)}\n")
        f.write(f"unmatched={unmatched}\n")
        for nm in markers:
            f.write(f"marker_tris[{nm}]={int((bmarkers == markers.index(nm)).sum())}\n")
    # save wall triangles for plotting / audit (compact npz)
    try:
        tri_names = [m[0] for m in marker_tris]
        tri_v = np.array([m[2] for m in marker_tris], dtype=np.float32)
        np.savez_compressed(base + ".surface.npz", names=np.array(tri_names), tris=tri_v)
    except Exception as exc:  # pragma: no cover
        print("surface cache skipped:", exc, flush=True)
    gmsh.finalize()


if __name__ == "__main__":
    main()
