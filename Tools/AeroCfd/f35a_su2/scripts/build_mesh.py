"""Build a body-fitted SU2 mesh around the F-35A component boxes with gmsh 5.

Coordinates written to SU2 are centred on the aircraft CG, nose towards -x,
up towards +z, span along y, so SU2's standard freestream (+x) and positive
AoA (lift +z) match the game's positive AoA (lift +X body).

Optional --half builds the right-hand half model (y >= 0) with a symmetry
plane at y = 0.  Only valid for component sets that touch the centreline
(e.g. the complete aircraft or the fuselage group).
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
    "all": None,
    "wing": ["WingInnerR", "WingInnerL", "WingOuterR", "WingOuterL"],
    "winginner": ["WingInnerR", "WingInnerL"],
    "wingouter": ["WingOuterR", "WingOuterL"],
    "stab": ["StabilatorR", "StabilatorL"],
    "vtail": ["VerticalTailR", "VerticalTailL"],
    "fuselage": ["FuselageNose", "FuselageCockpit", "FuselageCenter", "FuselageAft", "Nozzle"],
    "body": ["FuselageNose", "FuselageCockpit", "FuselageCenter", "FuselageAft", "Nozzle",
             "IntakeR", "IntakeL", "LERXR", "LERXL"],
}


def axis_angle_from_matrix(R):
    tr = np.trace(R)
    c = max(-1.0, min(1.0, (tr - 1.0) / 2.0))
    ang = math.acos(c)
    if ang < 1e-12:
        return (1.0, 0.0, 0.0), 0.0
    if abs(ang - math.pi) < 1e-8:
        diag = np.diag(R)
        ax = np.sqrt(np.maximum((diag + 1.0) / 2.0, 0.0))
        if R[0, 1] < 0: ax[1] = -ax[1]
        if R[0, 2] < 0: ax[2] = -ax[2]
        ax = ax / np.linalg.norm(ax)
        return tuple(ax), ang
    ax = np.array([R[2, 1] - R[1, 2], R[0, 2] - R[2, 0], R[1, 0] - R[0, 1]]) / (2.0 * math.sin(ang))
    return tuple(ax), ang


def add_boxes(occ, comps):
    cg_su2 = geom.A_BODY_TO_SU2 @ mr.CG
    tags = []
    for c in comps:
        c_su2, R, s = geom.comp_to_su2(c)
        t = occ.addBox(-s[0] / 2.0, -s[1] / 2.0, -s[2] / 2.0, s[0], s[1], s[2])
        axis, ang = axis_angle_from_matrix(R)
        occ.rotate([(3, t)], 0, 0, 0, axis[0], axis[1], axis[2], ang)
        occ.translate([(3, t)], *(c_su2 - cg_su2))
        tags.append((3, t))
    return tags


def build_model(comps, R_sphere, half):
    occ = gmsh.model.occ
    tags = add_boxes(occ, comps)
    fused = [tags[0]]
    for tool in tags[1:]:
        out, _ = occ.fuse(fused, [tool], removeObject=True, removeTool=True)
        fused = list(out)
    fused_vols = [t for d, t in fused if d == 3]
    # big box blocking the forbidden half space
    big = 4.0 * R_sphere
    if half:
        neg = occ.addBox(-big, -big, -big, 2 * big, big, 2 * big)
        out, _ = occ.cut(fused, [(3, neg)], removeObject=True, removeTool=True)
        solid = [(3, t) for d, t in out if d == 3]
        neg2 = occ.addBox(-big, -big, -big, 2 * big, big, 2 * big)
        sphere = occ.addSphere(0.0, 0.0, 0.0, R_sphere)
        out2, _ = occ.cut([(3, sphere)], [(3, neg2)], removeObject=True, removeTool=True)
        halfspheres = [t for d, t in out2 if d == 3]
        out3, _ = occ.cut([(3, halfspheres[0])], solid, removeObject=True, removeTool=True)
        fluid = [t for d, t in out3 if d == 3]
        solid = [t for d, t in solid]
        occ.synchronize()
        return fluid, fused_vols, solid
    sphere = occ.addSphere(0.0, 0.0, 0.0, R_sphere)
    out, _ = occ.cut([(3, sphere)], fused, removeObject=True, removeTool=True)
    fluid = [t for d, t in out if d == 3]
    occ.synchronize()
    return fluid, fused_vols, fused_vols


def box_classifier(comps):
    data = []
    for c in comps:
        c_su2, R, s = geom.comp_to_su2(c)
        R_body = geom.quat_rot_matrix(c.quat)
        data.append({
            "name": c.name,
            "center": np.array(c.center, float),
            "R_body": R_body,
            "half": s / 2.0,
        })
    return data


def classify_points(pts_su2, boxes, tol=2e-3):
    """Return list of component names whose box surface contains each point."""
    cg_su2 = geom.A_BODY_TO_SU2 @ mr.CG
    p_body = (pts_su2 + cg_su2) @ geom.A_BODY_TO_SU2  # (N,3): (A^T p^T)^T = p A
    names = []
    for i in range(len(p_body)):
        pb = p_body[i]
        m = None
        for b in boxes:
            pl = b["R_body"].T @ (pb - b["center"])
            a = np.abs(pl) - b["half"]
            if np.max(a) < tol and np.min(a) < -1e-6:
                # strictly outside? max(a)<tol and at least one near face:
                near = np.where(np.abs(a) < tol)[0]
                ok = False
                for ax in near:
                    if all(a[k] <= tol for k in range(3) if k != ax):
                        ok = True
                        break
                if ok:
                    m = b["name"]
                    break
        names.append(m)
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--components", default="all")
    ap.add_argument("--out", required=True)
    ap.add_argument("--hwall", type=float, default=0.25)
    ap.add_argument("--hfar", type=float, default=14.0)
    ap.add_argument("--R", type=float, default=90.0)
    ap.add_argument("--dmin", type=float, default=0.4)
    ap.add_argument("--dmax", type=float, default=10.0)
    ap.add_argument("--nthreads", type=int, default=16)
    ap.add_argument("--half", action="store_true")
    ap.add_argument("--sigmoid", action="store_true")
    args = ap.parse_args()

    all_comps = mr.f35_components()
    if args.components == "all":
        comps = all_comps
    elif args.components in PRESETS and PRESETS[args.components] is not None:
        names = set(PRESETS[args.components])
        comps = [c for c in all_comps if c.name in names]
    else:
        names = set(args.components.split(","))
        comps = [c for c in all_comps if c.name in names]
    if args.half:
        comps = [c for c in comps if c.center[1] >= -1e-6]
    print("components:", [c.name for c in comps], "half" if args.half else "full")

    gmsh.initialize()
    gmsh.option.setNumber("General.Terminal", 1)
    gmsh.option.setNumber("General.NumThreads", args.nthreads)
    gmsh.model.add("f35a")

    t0 = time.time()
    fluid, fused_vols, solids = build_model(comps, args.R, args.half)
    print(f"fused aircraft volumes: {fused_vols}, solid volumes: {solids}, fluid volumes: {fluid} in {time.time()-t0:.1f}s")
    if len(fluid) != 1:
        raise RuntimeError(f"expected one fluid volume, got {fluid}")

    # max radius of aircraft geometry for surface classification
    rmax_ac = 0.0
    for c in comps:
        pts = geom.comp_corners_su2(c)
        pts = pts - (geom.A_BODY_TO_SU2 @ mr.CG)
        rmax_ac = max(rmax_ac, float(np.linalg.norm(pts, axis=1).max()))

    surfs = gmsh.model.getBoundary([(3, fluid[0])], oriented=False, recursive=False)
    wall_surfs, far_surfs = [], []
    for d, s in surfs:
        bb = gmsh.model.getBoundingBox(d, s)
        # max radius of bbox corners
        rb = max(math.sqrt(x * x + y * y + z * z)
                 for x in (bb[0], bb[3]) for y in (bb[1], bb[4]) for z in (bb[2], bb[5]))
        if rb > 1.8 * rmax_ac:
            far_surfs.append((d, s))
        else:
            wall_surfs.append((d, s))
    print(f"boundary surfaces: {len(surfs)}, wall: {len(wall_surfs)}, far: {len(far_surfs)}")
    if not far_surfs:
        raise RuntimeError("no farfield surfaces identified")
    if not wall_surfs:
        raise RuntimeError("no wall surfaces identified")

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
    print(f"mesh generated in {time.time()-t0:.1f}s")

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

    etypes, etags, enodes = gmsh.model.mesh.getElements(3, fluid[0])
    tets = []
    for et, en in zip(etypes, enodes):
        if int(et) != 4:
            continue
        tets.append(np.asarray(en, dtype=np.int64).reshape(-1, 4))
    tets = np.vstack(tets) if tets else np.zeros((0, 4), dtype=np.int64)
    tets_idx = remap(tets)

    boxes = box_classifier(comps)
    markers = []
    btri_list, bmark_list = [], []
    ambiguous = 0
    unmatched = 0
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
        v = nodes[tris_idx]  # (n,3,3)
        cent = v.mean(axis=1)
        radii = np.linalg.norm(v, axis=2)  # (n,3)
        on_sphere = np.all(np.abs(radii - args.R) < 0.01 * args.R, axis=1)
        on_sym = np.all(np.abs(v[:, :, 1]) < 1e-3, axis=1) if args.half else np.zeros(len(tris_idx), bool)
        # wall candidates: neither sphere nor symmetry plane
        wall_mask = ~(on_sphere | on_sym)
        wall_idx = np.where(wall_mask)[0]
        if len(wall_idx):
            names = classify_points(cent[wall_idx], boxes)
            for k, nm in zip(wall_idx, names):
                if nm is None:
                    unmatched += 1
                    continue
                if nm not in markers:
                    markers.append(nm)
                btri_list.append(tris_idx[k])
                bmark_list.append(markers.index(nm))
        if on_sym.any():
            if "symmetry" not in markers:
                markers.append("symmetry")
            for k in np.where(on_sym)[0]:
                btri_list.append(tris_idx[k])
                bmark_list.append(markers.index("symmetry"))
            sym_tris += int(on_sym.sum())
        if on_sphere.any():
            if "farfield" not in markers:
                markers.append("farfield")
            for k in np.where(on_sphere)[0]:
                btri_list.append(tris_idx[k])
                bmark_list.append(markers.index("farfield"))
            far_tris_n += int(on_sphere.sum())

    btri = np.asarray(btri_list, dtype=np.int64)
    bmarkers = np.asarray(bmark_list, dtype=np.int64)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    write_su2(args.out, nodes, tets_idx, btri, bmarkers, markers)
    print(f"nodes={len(nodes)} tets={len(tets_idx)} btri={len(btri)} markers={markers} "
          f"unmatched={unmatched} sym_tris={sym_tris} far_tris={far_tris_n} -> {args.out}")
    base = os.path.splitext(args.out)[0]
    with open(base + ".meta.txt", "w") as f:
        f.write(f"components={','.join(c.name for c in comps)}\n")
        f.write(f"nodes={len(nodes)}\ntets={len(tets_idx)}\nR={args.R}\nhwall={args.hwall}\nhfar={args.hfar}\n")
        f.write(f"half={int(args.half)}\n")
        f.write(f"markers={','.join(markers)}\n")
        for nm in markers:
            f.write(f"marker_tris[{nm}]={int((bmarkers == markers.index(nm)).sum())}\n")
    gmsh.finalize()


if __name__ == "__main__":
    main()
