"""Open the F-35A intake/engine flow path and add a connected F135-style turbofan.

Run inside Blender 5.2 against the supplied art scene:

  blender --background Art/CF25R/f35a/F35A.blend \
      --python Tools/PartStudio/build_f35a_airflow.py -- --output <path.blend>

The script edits a copy of the source scene (never the input file):
  * removes the two DSI baffle plugs and the closed nozzle backdrop discs,
  * cuts an engine bay and two S-duct passages through the Mantle / Hull / Sponson
    volumes (boolean difference, hidden behind the new duct and engine shells),
  * builds hollow S-ducts, an inlet plenum, a hollow F135-style turbofan
    (fan, compressor, combustor, turbines, afterburner, flame holders) and an
    afterburner duct that opens into the existing nozzle,
  * runs geometric self-checks (closed manifolds, open area, ray transparency)
    and prints a JSON report.
"""
import argparse
import json
import math
import sys
from collections import Counter
from pathlib import Path

import bpy
import bmesh
from mathutils import Vector

Z_AXIS = Vector((0.0, 0.0, 1.0))

# S-duct control points (left side, -Y) and OUTER radii, metres. X = longitudinal.
# The duct starts inside the existing DSI throat; the boolean cutter extends
# further forward so the hull side wall and cowl no longer block the mouth.
DUCT_CTRL = [(-3.00, 0.970, -0.010), (-2.15, 0.925, -0.035), (-1.72, 0.910, -0.100),
             (-1.32, 0.870, -0.160), (-0.96, 0.800, -0.175), (-0.66, 0.700, -0.120),
             (-0.42, 0.580, -0.030), (-0.28, 0.520, 0.015)]
DUCT_RAD = [0.425, 0.415, 0.390, 0.365, 0.340, 0.315, 0.300, 0.290]
DUCT_CUT_START = (-3.64, 0.985, -0.005)
DUCT_WALL = 0.028
DUCT_CLEAR = 0.003
BAY_RADIUS = 0.630


def log(*args):
    print('F35 AIRFLOW:', *args, flush=True)


# ---------------------------------------------------------------------------
# Geometry helpers (world-space metres; engine axis = (Y=0, Z=0) along X)
# ---------------------------------------------------------------------------
def cr_sample(ctrl, radii, samples=6):
    """Uniform Catmull-Rom polyline with matching radius samples."""
    ctrl = [Vector(p) for p in ctrl]
    n = len(ctrl)
    pts, rad = [], []
    for i in range(n - 1):
        p0 = ctrl[i - 1] if i > 0 else ctrl[0] * 2.0 - ctrl[1]
        p1, p2 = ctrl[i], ctrl[i + 1]
        p3 = ctrl[i + 2] if i + 2 < n else ctrl[-1] * 2.0 - ctrl[-2]
        r0 = radii[i - 1] if i > 0 else radii[0]
        r1, r2 = radii[i], radii[i + 1]
        r3 = radii[i + 2] if i + 2 < n else radii[-1]
        for s in range(samples):
            t = s / samples
            t2, t3 = t * t, t * t * t
            p = 0.5 * ((2.0 * p1) + (-p0 + p2) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2
                       + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3)
            r = 0.5 * ((2.0 * r1) + (-r0 + r2) * t + (2.0 * r0 - 5.0 * r1 + 4.0 * r2 - r3) * t2
                       + (-r0 + 3.0 * r1 - 3.0 * r2 + r3) * t3)
            pts.append(p)
            rad.append(r)
    pts.append(ctrl[-1].copy())
    rad.append(radii[-1])
    return pts, rad


def transport_frames(pts):
    """Tangent frames along a polyline (parallel transport, no twist)."""
    n = len(pts)
    tangents = []
    for i in range(n):
        if i == 0:
            t = pts[1] - pts[0]
        elif i == n - 1:
            t = pts[-1] - pts[-2]
        else:
            t = pts[i + 1] - pts[i - 1]
        tangents.append(t.normalized())
    frames = []
    u = tangents[0].cross(Z_AXIS)
    if u.length < 1e-6:
        u = tangents[0].cross(Vector((0.0, 1.0, 0.0)))
    u.normalize()
    for i, t in enumerate(tangents):
        if i > 0:
            q = tangents[i - 1].rotation_difference(t)
            u = (q @ u)
            u = (u - t * u.dot(t)).normalized()
        v = t.cross(u).normalized()
        frames.append((t, u, v))
    return frames


def sweep_tube(pts, radii, nseg=44, thickness=0.0):
    """Return (verts, faces_outer, faces_inner, faces_rim) for a swept tube.

    thickness == 0 builds a solid capped tube (used as boolean cutter);
    thickness > 0 builds a closed thick-walled pipe (inner radius = r - thickness).
    """
    frames = transport_frames(pts)
    n = len(pts)
    verts = []
    for i, (c, r) in enumerate(zip(pts, radii)):
        t, u, v = frames[i]
        for j in range(nseg):
            a = 2.0 * math.pi * j / nseg
            verts.append(c + (u * math.cos(a) + v * math.sin(a)) * r)
    outer = []
    for i in range(n - 1):
        for j in range(nseg):
            k = (j + 1) % nseg
            a, b = i * nseg + j, i * nseg + k
            c2, d = (i + 1) * nseg + k, (i + 1) * nseg + j
            outer.append((a, b, c2, d))
    if thickness <= 0.0:
        # end caps as triangle fans around the ring centroid
        base = len(verts)
        verts.append(pts[0].copy())
        verts.append(pts[-1].copy())
        for j in range(nseg):
            k = (j + 1) % nseg
            outer.append((base, k, j))
            outer.append((base + 1, (n - 1) * nseg + j, (n - 1) * nseg + k))
        return verts, outer, [], []
    inner_off = len(verts)
    for i, (c, r) in enumerate(zip(pts, radii)):
        t, u, v = frames[i]
        ri = max(0.01, r - thickness)
        for j in range(nseg):
            a = 2.0 * math.pi * j / nseg
            verts.append(c + (u * math.cos(a) + v * math.sin(a)) * ri)
    inner = []
    for i in range(n - 1):
        for j in range(nseg):
            k = (j + 1) % nseg
            a, b = inner_off + i * nseg + j, inner_off + i * nseg + k
            c2, d = inner_off + (i + 1) * nseg + k, inner_off + (i + 1) * nseg + j
            inner.append((d, c2, b, a))
    rims = []
    for j in range(nseg):
        k = (j + 1) % nseg
        rims.append((j, k, inner_off + k, inner_off + j))
        a, b = (n - 1) * nseg + j, (n - 1) * nseg + k
        rims.append((inner_off + a, inner_off + b, b, a))
    return verts, outer, inner, rims


def closed_mesh(name, verts, faces, mats, mat_index=None):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in verts], [], [tuple(f) for f in faces])
    me.update(calc_edges=True)
    for m in mats:
        me.materials.append(m)
    if mat_index is not None:
        for poly, mi in zip(me.polygons, mat_index):
            poly.material_index = mi
    o = bpy.data.objects.new(name, me)
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(me)
    bm.free()
    for poly in me.polygons:
        poly.use_smooth = True
    me.update()
    return o


def revolve(name, profile, mats, mat_index, nseg=64, closed_loop=False):
    """Revolve an (x, r) profile around the X axis at Y=Z=0.

    closed_loop=True expects a closed profile loop (ring/tube); otherwise the
    profile must start and end on the axis (r=0) to close as a solid.
    """
    verts, rings = [], []
    for x, r in profile:
        if r <= 1e-9:
            rings.append([len(verts)] if not closed_loop else [])
            verts.append(Vector((x, 0.0, 0.0)))
        else:
            start = len(verts)
            for j in range(nseg):
                a = 2.0 * math.pi * j / nseg
                verts.append(Vector((x, r * math.cos(a), r * math.sin(a))))
            rings.append(list(range(start, start + nseg)))
    faces, midx = [], []
    count = len(profile)
    pairs = [(i, (i + 1) % count) for i in range(count if closed_loop else count - 1)]
    for i, (a, b) in enumerate(pairs):
        ra, rb = rings[a], rings[b]
        mi = mat_index[i] if mat_index else 0
        if len(ra) == 1 and len(rb) == 1:
            continue
        for j in range(nseg):
            k = (j + 1) % nseg
            if len(ra) == 1:
                faces.append((ra[0], rb[k], rb[j]))
            elif len(rb) == 1:
                faces.append((ra[j], ra[k], rb[0]))
            else:
                faces.append((ra[j], ra[k], rb[k], rb[j]))
            midx.append(mi)
    return closed_mesh(name, verts, faces, mats, midx)


def blade_rows(name, x_stage, nblades, r_hub_fn, r_tip, chord, stagger_hub, stagger_tip,
               thickness, mat, sections=4, skew=0.0):
    """Return verts/faces of nblades closed twisted blades around the X axis."""
    verts, faces = [], []
    for b in range(nblades):
        a0 = 2.0 * math.pi * b / nblades
        base = len(verts)
        for s in range(sections):
            f = s / (sections - 1)
            r = r_hub_fn + (r_tip - r_hub_fn) * f
            phi = math.radians(stagger_hub + (stagger_tip - stagger_hub) * f)
            c = chord * (1.0 - 0.10 * f)
            th = thickness * (1.0 - 0.35 * f)
            # tangential direction at (x, a0) is -sin(a) in Y, +cos(a) in Z
            ta = Vector((0.0, -math.sin(a0), math.cos(a0)))
            ax = Vector((1.0, 0.0, 0.0))
            chord_dir = (ta * math.cos(phi) + ax * math.sin(phi)).normalized()
            norm_dir = (-ta * math.sin(phi) + ax * math.cos(phi)).normalized()
            radial = Vector((0.0, math.cos(a0), math.sin(a0)))
            center = Vector((x_stage + skew * f, 0.0, 0.0)) + radial * r
            for sc, sn in ((0.5, 0.0), (0.0, 0.5), (-0.5, 0.0), (0.0, -0.5)):
                verts.append(center + chord_dir * (sc * c) + norm_dir * (sn * th))
        for s in range(sections - 1):
            for j in range(4):
                k = (j + 1) % 4
                p0 = base + s * 4 + j
                p1 = base + s * 4 + k
                p2 = base + (s + 1) * 4 + k
                p3 = base + (s + 1) * 4 + j
                faces.append((p0, p1, p2, p3))
        faces.append((base + 0, base + 3, base + 2, base + 1))
        top = base + (sections - 1) * 4
        faces.append((top + 0, top + 1, top + 2, top + 3))
    return verts, faces, mat


def combine(parts):
    """Concatenate (verts, faces, material_index) tuples into one mesh."""
    verts, faces, midx = [], [], []
    for v, f, mi in parts:
        off = len(verts)
        verts.extend(v)
        for face in f:
            faces.append(tuple(i + off for i in face))
            midx.append(mi)
    return verts, faces, midx


def gp(x, r):
    return (x, r)


# ---------------------------------------------------------------------------
# Object removal / boolean helpers
# ---------------------------------------------------------------------------
def kill(prefixes=(), exact=()):
    removed = []
    for o in list(bpy.data.objects):
        if o.type != 'MESH':
            continue
        n = o.name
        if n in exact or any(n == p or (p.endswith('.') and n.startswith(p)) for p in prefixes):
            removed.append(n)
            bpy.data.objects.remove(o, do_unlink=True)
    return removed


def apply_boolean(target_name, cutter, label=''):
    obj = bpy.data.objects.get(target_name)
    if obj is None:
        return False
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    mod = obj.modifiers.new(name='cut' + label, type='BOOLEAN')
    mod.operation = 'DIFFERENCE'
    mod.solver = 'EXACT'
    mod.object = cutter
    try:
        bpy.ops.object.modifier_apply(modifier=mod.name)
    except Exception as exc:  # pragma: no cover - surfaced in build log
        log('BOOLEAN FAILED', target_name, exc)
        obj.modifiers.remove(mod)
        return False
    return True


def object_ok(name):
    o = bpy.data.objects.get(name)
    return o is not None and len(o.data.polygons) > 0


# ---------------------------------------------------------------------------
# Main build
# ---------------------------------------------------------------------------
def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    ap = argparse.ArgumentParser()
    ap.add_argument('--output', required=True)
    ap.add_argument('--report', default='')
    args = ap.parse_args(argv)

    scene = bpy.context.scene
    root = bpy.data.objects.get('F-35A   |   AIRFRAME')
    if root is None:
        raise RuntimeError('F-35A | AIRFRAME root empty not found')
    mat = {m.name: m for m in bpy.data.materials}
    needed = ['inlet', 'intake', 'throat', 'nzShroud', 'nzLip', 'nzSteel', 'nzHeat', 'nzSlate',
              'nzRim', 'nzWell', 'nzCarbon', 'nzBrass', 'nzAsh', 'nzClank' if 'nzClank' in mat else 'nzClamp']
    for k in needed:
        if k not in mat:
            raise RuntimeError('Missing material ' + k)

    coll_new = bpy.data.collections.new('07b Airflow and engine')
    scene.collection.children.link(coll_new)

    def adopt(obj):
        for c in list(obj.users_collection):
            c.objects.unlink(obj)
        coll_new.objects.link(obj)
        obj.parent = root
        obj.matrix_parent_inverse = root.matrix_world.inverted()
        return obj

    # ---- 1. remove fake plugs / closed nozzle backdrop -------------------
    removed = kill(prefixes=('nz.annulus.', 'nz.relief.', 'nz.fluting.'),
                   exact={'DSI.Baffle.L', 'DSI.Baffle.R', 'nz.recess', 'nz.recessedCentre',
                          'nz.centre', 'nz.blackout', 'nz.edgeShadow'})
    log('removed', len(removed), 'blocking objects')

    # ---- 2. S-duct cutters (left = -Y, right = +Y) ------------------------
    def cutter_curve(side):
        """Solid cutter path: starts in front of the mouth, follows the duct and
        runs 0.14 m past the open duct tip so the plenum port clears the full bore."""
        full_ctrl = [DUCT_CUT_START] + DUCT_CTRL
        full_rad = [DUCT_RAD[0] + 0.010] + [r + DUCT_CLEAR for r in DUCT_RAD]
        ctrl = [(x, side * y, z) for x, y, z in full_ctrl]
        tail = Vector(ctrl[-1]) + (Vector(ctrl[-1]) - Vector(ctrl[-2])).normalized() * 0.14
        ctrl.append(tail)
        full_rad.append(DUCT_RAD[-1] + DUCT_CLEAR)
        pts, rad = cr_sample(ctrl, full_rad, samples=7)
        return pts, rad

    ducts = {}
    for side in (-1, 1):
        tag = 'L' if side < 0 else 'R'
        ctrl = [(x, side * y, z) for x, y, z in DUCT_CTRL]
        pts, rad = cr_sample(ctrl, DUCT_RAD, samples=7)
        ducts[tag] = (pts, rad)
        # solid cutter (radius + clearance)
        cpts, crad = cutter_curve(side)
        cv, cf, _, _ = sweep_tube(cpts, crad, nseg=32, thickness=0.0)
        cutter = closed_mesh('CUT_Duct.' + tag, cv, cf, [mat['nzShroud']])
        scene.collection.objects.link(cutter)
        bpy.context.view_layer.update()
        for target in ('DSI.Mantle.' + tag, 'Hull.Spar', 'Sponson.Aft.' + tag):
            if object_ok(target):
                ok = apply_boolean(target, cutter, 'Duct' + tag)
                log('duct cut', target, ok)
        bpy.data.objects.remove(cutter, do_unlink=True)

    # ---- 3. engine bay cutter --------------------------------------------
    bay_profile = [(-0.812, 0.0), (-0.812, BAY_RADIUS), (5.872, BAY_RADIUS), (5.872, 0.0)]
    bay = revolve('CUT_Bay', bay_profile, [mat['nzShroud']], None, nseg=96)
    scene.collection.objects.link(bay)
    bpy.context.view_layer.update()
    for target in ('DSI.Mantle.L', 'DSI.Mantle.R', 'Sponson.Aft.L', 'Sponson.Aft.R', 'Hull.Spar',
                   'tlB.PivotShroud.L', 'tlB.PivotShroud.R'):
        if object_ok(target):
            log('bay cut', target, apply_boolean(target, bay, 'Bay'))
    # keep the cutter around: reused to cut the plenum ports below? no, remove
    bpy.data.objects.remove(bay, do_unlink=True)

    # ---- 4. hollow S-ducts ------------------------------------------------
    for side in (-1, 1):
        tag = 'L' if side < 0 else 'R'
        pts, rad = ducts[tag]
        v, fo, fi, fr = sweep_tube(pts, rad, nseg=28, thickness=DUCT_WALL)
        faces = fo + fi + fr
        midx = [0] * len(fo) + [1] * len(fi) + [0] * len(fr)
        o = closed_mesh('Airflow.SDuct.' + tag, v, faces, [mat['intake'], mat['inlet']], midx)
        adopt(o)
        log('duct', tag, 'verts', len(v), 'faces', len(faces))

    # ---- 5. inlet plenum (hollow cup, ports cut below) --------------------
    plenum_profile = [(-0.805, 0.0), (-0.803, 0.22), (-0.790, 0.42), (-0.755, 0.555), (-0.700, 0.622),
                      (0.120, 0.622), (0.120, 0.548), (-0.640, 0.548), (-0.665, 0.50),
                      (-0.678, 0.25), (-0.682, 0.0)]
    # segment materials: outer skin 0, inner cavity 1
    plenum_midx = [0] * 5 + [1] * 5
    plenum = revolve('Airflow.InletPlenum', plenum_profile, [mat['nzShroud'], mat['inlet']],
                     plenum_midx, nseg=48)
    scene.collection.objects.link(plenum)
    bpy.context.view_layer.update()
    for side in (-1, 1):
        tag = 'L' if side < 0 else 'R'
        cpts, crad = cutter_curve(side)
        cv, cf, _, _ = sweep_tube(cpts, crad, nseg=32, thickness=0.0)
        cutter = closed_mesh('CUT_Port.' + tag, cv, cf, [mat['nzShroud']])
        scene.collection.objects.link(cutter)
        bpy.context.view_layer.update()
        log('plenum port cut', tag, apply_boolean('Airflow.InletPlenum', cutter, 'Port' + tag))
        bpy.data.objects.remove(cutter, do_unlink=True)
    plenum = adopt(bpy.data.objects['Airflow.InletPlenum'])

    # ---- 6. engine casing (fan case + bypass duct + afterburner feed) -----
    # outer 0.622 fills the bay bore; inner 0.555 (fan), 0.548 (bypass), 0.505 (AB)
    case_profile = [(0.120, 0.622), (0.120, 0.557), (1.440, 0.557), (1.460, 0.548),
                    (4.300, 0.548), (4.700, 0.505), (4.700, 0.622)]
    # closed_loop pairs: 0 front rim, 1 fan inner, 2 step, 3 bypass inner, 4 AB taper, 5 AB rim, 6 outer skin
    case_midx = [0, 1, 1, 1, 0, 0, 0]
    case = revolve('Engine.Case', case_profile, [mat['nzShroud'], mat['inlet']], case_midx,
                   nseg=48, closed_loop=True)
    adopt(case)

    ab_profile = [(4.700, 0.622), (4.700, 0.505), (5.800, 0.505), (5.800, 0.627), (5.860, 0.627),
                  (5.860, 0.505), (4.700, 0.505)]
    # simpler closed loop: outer skin + inner liner + rims
    ab_profile = [(4.700, 0.622), (5.800, 0.622), (5.800, 0.627), (5.860, 0.627), (5.860, 0.505),
                  (4.700, 0.505)]
    ab_midx = [0, 0, 0, 1, 1, 0]
    ab = revolve('Engine.AfterburnerDuct', ab_profile, [mat['nzShroud'], mat['nzHeat']], ab_midx,
                 nseg=48, closed_loop=True)
    adopt(ab)

    # ---- 7. fan: spinner + 3 stages --------------------------------------
    spinner_profile = [(0.170, 0.0), (0.215, 0.040), (0.300, 0.090), (0.420, 0.140),
                       (0.540, 0.176), (0.640, 0.190), (0.640, 0.0)]
    spinner = revolve('Engine.SpinnerTmp', spinner_profile, [mat['nzSteel']], None, nseg=48)
    fan_parts = []
    # (x, blades, hub_r, tip_r, chord, stagger hub->tip)
    fan_stages = [(0.735, 14, 0.186, 0.538, 0.205, 28.0, 58.0),
                  (0.965, 16, 0.188, 0.532, 0.190, 30.0, 58.0),
                  (1.185, 14, 0.190, 0.527, 0.172, 32.0, 57.0)]
    for x, nb, rh, rt, chord, sh, st in fan_stages:
        v, f, _ = blade_rows('fan', x, nb, rh, rt, chord, sh, st, 0.016, mat['nzSteel'], sections=3)
        fan_parts.append((v, f, 0))
    fv, ff, _ = combine([(list(spinner.data.vertices[i].co for i in range(len(spinner.data.vertices))), [], 0)])
    # merge spinner mesh data + blades into single Engine.Fan object
    sp_me = spinner.data
    base_verts = [v.co.copy() for v in sp_me.vertices]
    base_faces = [tuple(p.vertices) for p in sp_me.polygons]
    all_v, all_f = list(base_verts), list(base_faces)
    for v, f, _ in fan_parts:
        off = len(all_v)
        all_v.extend(v)
        all_f.extend(tuple(i + off for i in face) for face in f)
    fan = closed_mesh('Engine.Fan', all_v, all_f, [mat['nzSteel']], [0] * len(all_f))
    bpy.data.objects.remove(spinner, do_unlink=True)
    bpy.data.meshes.remove(sp_me)
    adopt(fan)

    # ---- 8. core cowl, splitter, hub -------------------------------------
    split_profile = [(1.405, 0.338), (1.455, 0.352), (1.620, 0.352), (1.620, 0.304),
                     (1.470, 0.304), (1.425, 0.320)]
    split = revolve('Engine.Splitter', split_profile, [mat['nzLip'], mat['inlet']], [0, 0, 0, 1, 1, 0],
                    nseg=40, closed_loop=True)
    adopt(split)

    cowl_profile = [(1.455, 0.304), (1.455, 0.345), (2.800, 0.345), (3.100, 0.332),
                    (3.600, 0.318), (4.200, 0.300), (4.720, 0.285), (4.720, 0.255),
                    (4.300, 0.262), (3.620, 0.268), (3.580, 0.286), (2.800, 0.298)]
    cowl_midx = [0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1]
    cowl = revolve('Engine.CoreCowl', cowl_profile, [mat['nzShroud'], mat['inlet']], cowl_midx,
                   nseg=40, closed_loop=True)
    adopt(cowl)

    hub_profile = [(1.400, 0.0), (1.400, 0.100), (1.470, 0.115), (2.800, 0.152), (3.600, 0.160),
                   (4.300, 0.135), (4.760, 0.0)]
    hub = revolve('Engine.CoreHub', hub_profile, [mat['nzSteel']], None, nseg=40)
    adopt(hub)

    # ---- 9. compressor / combustor / turbine stages -----------------------
    comp_parts = []
    for i, x in enumerate((1.720, 1.880, 2.040, 2.200, 2.360, 2.520)):
        # hub radius interpolated along the spindle
        f = (x - 1.470) / (2.800 - 1.470)
        rh = 0.115 + (0.152 - 0.115) * f + 0.004
        rt = 0.292
        v, fc, _ = blade_rows('c', x, 18, rh, rt, 0.095, 34.0 + i * 2.0, 56.0, 0.010, mat['nzSteel'], sections=2)
        comp_parts.append((v, fc, 0))
    cv, cf, cm = combine(comp_parts)
    adopt(closed_mesh('Engine.Compressor', cv, cf, [mat['nzSteel']], cm))

    comb_profile = [(2.850, 0.246), (2.870, 0.256), (3.540, 0.256), (3.560, 0.246),
                    (3.560, 0.196), (3.540, 0.186), (2.870, 0.186), (2.850, 0.196)]
    comb = revolve('Engine.Combustor', comb_profile, [mat['nzHeat']], [0] * 8, nseg=36, closed_loop=True)
    adopt(comb)

    turb_parts = []
    # HPT (1 stage, 28 blades) + LPT (2 stages, 24 blades)
    for x, nb, rh, rt, chord in ((3.660, 20, 0.162, 0.262, 0.088), (3.940, 20, 0.155, 0.262, 0.092),
                                 (4.180, 20, 0.150, 0.258, 0.096)):
        v, ft, _ = blade_rows('t', x, nb, rh, rt, chord, 34.0, 54.0, 0.010, mat['nzHeat'], sections=2)
        turb_parts.append((v, ft, 0))
    tv, tf, tm = combine(turb_parts)
    adopt(closed_mesh('Engine.Turbine', tv, tf, [mat['nzHeat']], tm))

    # ---- 10. fuel spray ring and flame holders in the afterburner ---------
    fuel_profile = [(4.800, 0.365), (4.818, 0.372), (4.836, 0.365), (4.818, 0.358)]
    fuel_ring = revolve('fuel', fuel_profile, [mat['nzBrass']], [0] * 4, nseg=32, closed_loop=True)
    fv, ff = [v.co.copy() for v in fuel_ring.data.vertices], [tuple(p.vertices) for p in fuel_ring.data.polygons]
    bpy.data.objects.remove(fuel_ring, do_unlink=True)
    # radial fuel injectors (12) from casing wall to the spray ring
    extra_parts = []
    for k in range(12):
        a = 2.0 * math.pi * (k + 0.5) / 12
        d = Vector((0.0, math.cos(a), math.sin(a)))
        # small box rod from r=0.365 to r=0.505 at x=4.818
        r0, r1, th, x0, x1 = 0.36, 0.508, 0.012, 4.808, 4.828
        u = Vector((1.0, 0.0, 0.0))
        p = Vector((0.0, 0.0, 0.0))
        ring = []
        for r in (r0, r1):
            c = d * r
            for sx, sn in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                ring.append(c + u * (sx * 0.5 * (x1 - x0)) + Vector((0.0, -math.sin(a), math.cos(a))) * (sn * th * 0.5))
        b0 = len(fv)
        fv.extend(ring)
        ff.extend([(b0, b0 + 3, b0 + 2, b0 + 1), (b0 + 4, b0 + 5, b0 + 6, b0 + 7),
                   (b0, b0 + 1, b0 + 5, b0 + 4), (b0 + 1, b0 + 2, b0 + 6, b0 + 5),
                   (b0 + 2, b0 + 3, b0 + 7, b0 + 6), (b0 + 3, b0, b0 + 4, b0 + 7)])
    fuel_obj = closed_mesh('Engine.FuelSpray', fv, ff, [mat['nzBrass']], [0] * len(ff))
    adopt(fuel_obj)

    fh_parts = []
    for R in (0.270, 0.365, 0.455):
        loop = [(4.935, R - 0.004), (4.965, R - 0.022), (5.060, R - 0.022), (5.060, R + 0.022),
                (4.965, R + 0.022), (4.935, R + 0.004)]
        rg = revolve('fh', loop, [mat['nzHeat']], [0] * 6, nseg=36, closed_loop=True)
        vv = [v.co.copy() for v in rg.data.vertices]
        ffaces = [tuple(p.vertices) for p in rg.data.polygons]
        off = len(fh_parts)
        fh_parts.append((vv, ffaces, 0))
        bpy.data.objects.remove(rg, do_unlink=True)
    # radial flame-holder spokes (8) between rings / casing
    for k in range(8):
        a = 2.0 * math.pi * k / 8
        d = Vector((0.0, math.cos(a), math.sin(a)))
        t = Vector((0.0, -math.sin(a), math.cos(a)))
        r0, r1, th, x0, x1 = 0.235, 0.505, 0.016, 4.960, 5.030
        ring = []
        for r in (r0, r1):
            c = d * r
            for sx, sn in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                ring.append(c + Vector((sx * 0.5 * (x1 - x0), 0.0, 0.0)) + t * (sn * th * 0.5))
        b0 = 0
        vv = ring
        ffaces = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
        fh_parts.append((vv, ffaces, 0))
    fhv, fhf, fhm = combine(fh_parts)
    fh_obj = closed_mesh('Engine.FlameHolders', fhv, fhf, [mat['nzHeat']], fhm)
    adopt(fh_obj)

    bpy.context.view_layer.update()

    # ---- 11. self-check report -------------------------------------------
    report = self_check(removed)
    if args.report:
        Path(args.report).write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding='utf-8')
    log('SELF CHECK PASS =', report['passed'], 'failures:', report['failures'])

    # parent link: root empty keeps everything under F-35A | AIRFRAME (already set)
    scene['f35a_airflow_report'] = json.dumps({'passed': report['passed'], 'summary': report['summary']})
    bpy.context.preferences.filepaths.save_version = 0
    out = Path(args.output)
    out.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(out), compress=True)
    log('saved', out)


def self_check(removed):
    """Geometric checks on the modified scene (world-space ray casts + topology)."""
    import bmesh as _bm
    dg = bpy.context.evaluated_depsgraph_get()
    objs = {o.name: o for o in bpy.data.objects if o.type == 'MESH'}
    report = {'removed': removed, 'failures': [], 'checks': {}}
    fail = report['failures']

    def hit(origin, direction):
        origin = Vector(origin)
        direction = Vector(direction)
        dlen = direction.length
        if dlen < 1e-9:
            return None
        direction = direction / dlen
        best = None
        for name, o in objs.items():
            inv = o.matrix_world.inverted()
            lo = inv @ origin
            ld = (inv.to_3x3() @ direction).normalized()
            ok, loc, nor, idx = o.ray_cast(lo, ld, distance=100.0, depsgraph=dg)
            if not ok:
                continue
            w = o.matrix_world @ loc
            t = (w - origin).dot(direction)
            if t > 1e-4 and (best is None or t < best[0]):
                best = (t, name, w)
        return best

    # 1. topology of new objects: closed manifold for all Engine/Airflow objects
    topo = {}
    for name in sorted(objs):
        o = objs[name]
        if not (name.startswith('Engine.') or name.startswith('Airflow.')):
            continue
        bm = _bm.new()
        bm.from_mesh(o.data)
        nonman = sum(1 for e in bm.edges if len(e.link_faces) != 2)
        bnd = sum(1 for e in bm.edges if len(e.link_faces) == 1)
        bm.free()
        topo[name] = {'nonmanifold_edges': nonman, 'boundary_edges': bnd, 'polygons': len(o.data.polygons),
                      'triangles': sum(len(p.vertices) - 2 for p in o.data.polygons)}
        if nonman or bnd:
            fail.append('open/nonmanifold new mesh: %s nonman=%d boundary=%d' % (name, nonman, bnd))
    report['checks']['new_mesh_topology'] = topo

    # 2. banned plug/backdrop objects are gone
    for banned in ('DSI.Baffle.L', 'DSI.Baffle.R', 'nz.recess', 'nz.recessedCentre', 'nz.centre',
                   'nz.blackout', 'nz.edgeShadow'):
        if banned in objs:
            fail.append('blocking object still present: ' + banned)

    # 3. intake throat -> S-duct -> plenum -> fan: streamlines must reach the fan face
    offsets = [(0.0, 0.0), (0.17, 0.0), (-0.17, 0.0), (0.0, 0.17), (0.0, -0.17),
               (0.12, 0.12), (-0.12, 0.12), (0.12, -0.12), (-0.12, -0.12)]
    for side in (-1, 1):
        tag = 'L' if side < 0 else 'R'
        clear = 0
        blocked_list = []
        ctrl = [(-3.56, side * 0.985, -0.005)] + [(x, side * y, z) for x, y, z in DUCT_CTRL]
        crad = [0.40, 0.40] + DUCT_RAD
        base_pts, base_rad = cr_sample(ctrl, crad, samples=8)
        frames = transport_frames(base_pts)
        for du, dv in offsets:
            pts = []
            for (p, r), (t, u, v) in zip(zip(base_pts, base_rad), frames):
                # keep the offset inside the local inner bore; offsets use the local frame
                scale = max(0.0, (r - DUCT_WALL - 0.03)) / max(r, 1e-6)
                pts.append(p + (u * du + v * dv) * scale)
            blocked = None
            for a, b in zip(pts, pts[1:]):
                step = (b - a).length
                h = hit(a, b - a)
                if h is not None and h[0] < step - 1e-4:
                    if not h[1].startswith(('Engine.Fan', 'Engine.Case')):
                        blocked = (h[1], round(h[2].x, 2))
                        break
            if blocked is None:
                blocked_list.append(blocked)
            else:
                blocked_list.append(blocked)
                continue
            clear += 1
        # centre tip must look straight into the fan face inside the plenum
        h = hit(base_pts[-1], Vector((1.0, 0.0, 0.0)))
        fan_face = None if h is None else (h[1], round(h[2].x, 2))
        fan_ok = h is not None and h[1].startswith('Engine.') and h[2].x >= 0.10
        report['checks']['intake_to_engine_' + tag] = {'streamlines': len(offsets), 'clear': clear,
                                                       'fan_face_hit': fan_face, 'fan_face_ok': fan_ok,
                                                       'blocked': [b for b in blocked_list if b][:4]}
        if clear != len(offsets) or not fan_ok:
            fail.append('intake %s -> engine path not fully clear: %d/%d fan=%s (%s)' % (
                tag, clear, len(offsets), fan_face, [b for b in blocked_list if b][:4]))

    # 4a. bypass annulus (x=1.5, r 0.36..0.50) must stay open to the nozzle exit
    thin = ('Engine.FlameHolders', 'Engine.FuelSpray', 'Engine.Turbine', 'Engine.CoreHub')
    free_bypass = total_bypass = 0
    blockers = Counter()
    for ir in range(4):
        rr = 0.365 + ir * 0.04
        for ia in range(24):
            a = 2.0 * math.pi * ia / 24
            y, z = rr * math.cos(a), rr * math.sin(a)
            total_bypass += 1
            p = Vector((1.50, y, z))
            blocked = None
            for _ in range(16):
                h = hit(p, Vector((1.0, 0.0, 0.0)))
                if h is None or h[2].x > 6.75:
                    break
                if not (h[1] in thin or h[1].startswith('nz.')):
                    blocked = h[1]
                    break
                p = Vector((h[2].x + 0.003, y, z))
            if blocked:
                blockers[blocked] += 1
            else:
                free_bypass += 1
    report['checks']['bypass_duct_to_exit'] = {'rays': total_bypass, 'clear': free_bypass, 'blockers': dict(blockers)}
    if free_bypass != total_bypass:
        fail.append('bypass duct blocked: %d/%d (%s)' % (free_bypass, total_bypass, dict(blockers)))

    # 4b. afterburner to nozzle exit: disc r<=0.48 from x=4.78
    free_ab = total_ab = 0
    ab_block = Counter()
    for iy in range(-7, 8):
        for iz in range(-7, 8):
            y, z = iy * 0.47 / 7.0, iz * 0.47 / 7.0
            if y * y + z * z > 0.48 * 0.48:
                continue
            total_ab += 1
            p = Vector((4.78, y, z))
            blocked = None
            for _ in range(24):
                h = hit(p, Vector((1.0, 0.0, 0.0)))
                if h is None or h[2].x > 6.75:
                    break
                if not (h[1] in ('Engine.FlameHolders', 'Engine.FuelSpray', 'Engine.CoreHub') or h[1].startswith('nz.')):
                    blocked = h[1]
                    break
                p = Vector((h[2].x + 0.003, y, z))
            if blocked:
                ab_block[blocked] += 1
            else:
                free_ab += 1
    report['checks']['afterburner_to_nozzle_exit'] = {'rays': total_ab, 'clear': free_ab, 'blockers': dict(ab_block)}
    if total_ab == 0 or free_ab < 0.97 * total_ab:
        fail.append('afterburner -> nozzle blocked: %d/%d (%s)' % (free_ab, total_ab, dict(ab_block)))

    # 5. what is visible looking into the nozzle from behind (r<=0.44)?
    c = Counter()
    for iy in range(-6, 7):
        for iz in range(-6, 7):
            y, z = iy * 0.44 / 6.0, iz * 0.44 / 6.0
            if y * y + z * z > 0.45 * 0.45:
                continue
            h = hit(Vector((9.0, y, z)), Vector((-1.0, 0.0, 0.0)))
            c[h[1] if h else 'OPEN'] += 1
    report['checks']['nozzle_rear_first_hit'] = dict(c)
    bad_rear = [k for k in c if k.startswith(('Hull', 'DSI.', 'Sponson', 'tlB', 'Engine.Case'))]
    if bad_rear:
        fail.append('unexpected solids visible behind nozzle: ' + str(bad_rear))

    # 6. stats
    all_mesh = list(objs.values())
    report['summary'] = {
        'objects': len(all_mesh),
        'triangles': sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in all_mesh),
        'new_objects': sorted(topo),
        'new_triangles': sum(v['triangles'] for v in topo.values()),
    }
    report['passed'] = not fail
    return report

if __name__ == '__main__':
    main()
