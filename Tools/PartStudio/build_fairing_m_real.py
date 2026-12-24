"""Build realistic fairing_m (2.5 m x 3.4 m two-piece payload fairing, M1 #5).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_fairing_m_real.py -- Art/CF25R/fairing_m

Envelope: 2.5 m diameter x 3.4 m high, origin at centre, +Z = nose, -Z = base.
Two longitudinal halves split on the X=0 plane (seams at front/back centreline, gap 8 mm).
"""
import bpy as b
import bmesh
import json
import math
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt, asin, acos
from mathutils import Vector, Matrix

out = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
out.mkdir(parents=True, exist_ok=True)
PART_ID = 'fairing_m'
W, D, H = 2.5, 2.5, 3.4
TOP_Z, BOT_Z = H / 2.0, -H / 2.0

b.ops.wm.read_factory_settings(use_empty=True)
scene = b.context.scene
scene.unit_settings.system = 'METRIC'
scene.render.engine = 'CYCLES'
scene.cycles.samples = 28
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 6
scene.view_settings.view_transform = 'AgX'
try:
    scene.view_settings.look = 'AgX - Medium High Contrast'
except Exception:
    pass
scene.world = b.data.worlds.new('Fairing Studio World')
scene.world.use_nodes = True
scene.world.node_tree.nodes['Background'].inputs[0].default_value = (0.022, 0.028, 0.040, 1.0)
scene.world.node_tree.nodes['Background'].inputs[1].default_value = 0.55

# ----------------------------------------------------------------------------
# Materials
# ----------------------------------------------------------------------------
materials = {}


def material(name, rgb, metal, rough):
    m = b.data.materials.new(name)
    m.use_nodes = True
    bs = m.node_tree.nodes.get('Principled BSDF')
    bs.inputs['Base Color'].default_value = (*rgb, 1.0)
    bs.inputs['Metallic'].default_value = metal
    bs.inputs['Roughness'].default_value = rough
    m.diffuse_color = (*rgb, 1.0)
    materials[name] = m
    return m


CERAMIC = material('MB.FairingWhite', (0.585, 0.570, 0.525), 0.08, 0.40)
ACOUSTIC = material('MB.AcousticBlanket', (0.52, 0.39, 0.20), 0.15, 0.68)
AL = material('MB.AlLithium2195', (0.415, 0.445, 0.425), 0.86, 0.38)
TITAN = material('MB.Titanium6Al4V', (0.31, 0.33, 0.36), 0.82, 0.40)
ANOD = material('MB.AlAnodized7075', (0.105, 0.130, 0.165), 0.62, 0.42)
STEEL = material('MB.Steel17-7', (0.58, 0.60, 0.63), 0.92, 0.25)
DARK = material('MB.Gunmetal', (0.036, 0.042, 0.052), 0.72, 0.33)
AMBER = material('MB.AmberAnodized', (0.78, 0.34, 0.025), 0.46, 0.28)
WHITE = material('MB.MarkingWhite', (0.82, 0.80, 0.72), 0.08, 0.52)
BRASS = material('MB.Brass', (0.62, 0.44, 0.16), 0.86, 0.30)

# ----------------------------------------------------------------------------
# Geometry helpers
# ----------------------------------------------------------------------------
group = None


def point(a, r, z):
    return (r * sin(a), -r * cos(a), z)


def cyl(az_deg, r, z):
    return Vector(point(radians(az_deg), r, z))


def tangent(a):
    return Vector((cos(a), sin(a), 0.0))


def angles(n, start=0.0):
    return [start + 2.0 * pi * i / n for i in range(n)]


def finish_mesh(o, smooth=True, angle=0.50):
    me = o.data
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    if smooth:
        for f in bm.faces:
            f.smooth = True
        for e in bm.edges:
            e.smooth = len(e.link_faces) == 2 and e.calc_face_angle(0.0) < angle
    bm.to_mesh(me)
    bm.free()
    me.update()
    return o


def mesh_obj(name, verts, faces, mat, loc=(0, 0, 0), rot=None, smooth=False, sharp=0.50):
    me = b.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.update()
    o = b.data.objects.new(name, me)
    group.objects.link(o)
    o.location = loc
    if rot is not None:
        o.rotation_euler = rot
    if mat is not None:
        me.materials.append(mat)
    return finish_mesh(o, smooth=smooth, angle=sharp)


def lathe(name, profile, mat, n=96, loc=(0, 0, 0), rot=None, smooth=True, sharp=0.50):
    v = []
    f = []
    rings = []
    for r, z in profile:
        if r == 0:
            rings.append(list(range(len(v), len(v) + 1)))
            v.append((0.0, 0.0, z))
        else:
            rings.append(list(range(len(v), len(v) + n)))
            v.extend(point(a, r, z) for a in angles(n))
    for lo, hi in zip(rings, rings[1:] + rings[:1]):
        if len(lo) == len(hi) == 1:
            continue
        for j in range(n):
            k = (j + 1) % n
            face = [lo[j % len(lo)], lo[k % len(lo)], hi[k % len(hi)], hi[j % len(hi)]]
            uniq = []
            for idx in face:
                if idx not in uniq:
                    uniq.append(idx)
            if len(uniq) >= 3:
                f.append(tuple(uniq))
    return mesh_obj(name, v, f, mat, loc=loc, rot=rot, smooth=smooth, sharp=sharp)


def half_shell(name, profile, side, gap_half=0.004, nseg=48, mat=None, sharp=0.48):
    """Sweep a closed (r,z) profile over one half (x>0 right, x<0 left) with a real split-plane gap."""
    verts = []
    rings = []
    for r, z in profile:
        if r <= gap_half * 1.02:
            delta = 0.0
        else:
            delta = asin(min(0.9, gap_half / r))
        if side == 'right':
            a0, a1 = delta, pi - delta
        else:
            a0, a1 = pi + delta, 2.0 * pi - delta
        ring = []
        for j in range(nseg + 1):
            a = a0 + (a1 - a0) * j / nseg
            ring.append(len(verts))
            verts.append((r * sin(a), -r * cos(a), z))
        rings.append(ring)
    m = len(profile)
    faces = []
    for i in range(m):
        ni = (i + 1) % m
        for j in range(nseg):
            faces.append((rings[i][j], rings[i][j + 1], rings[ni][j + 1], rings[ni][j]))
    # split-plane edge caps (ngons of the closed cross-section)
    cap_start = [rings[i][0] for i in range(m)]
    cap_end = [rings[i][nseg] for i in reversed(range(m))]
    faces.append(tuple(cap_start))
    faces.append(tuple(cap_end))
    return mesh_obj(name, verts, faces, mat, smooth=True, sharp=sharp)


def disc_profile(rad, depth, chamfer=0.0025):
    c = min(chamfer, depth * 0.25, rad * 0.2)
    return [(0.0, -depth / 2), (rad - c, -depth / 2), (rad, -depth / 2 + c),
            (rad, depth / 2 - c), (rad - c, depth / 2), (0.0, depth / 2)]


def pipe(name, points, radius, mat, res=2):
    data = b.data.curves.new(name, 'CURVE')
    data.dimensions = '3D'
    data.bevel_depth = radius
    data.bevel_resolution = min(res, 2)
    data.use_fill_caps = True
    sp = data.splines.new('POLY')
    sp.points.add(len(points) - 1)
    for p, v in zip(sp.points, points):
        p.co = (v[0], v[1], v[2], 1.0)
    o = b.data.objects.new(name, data)
    group.objects.link(o)
    data.materials.append(mat)
    return o


def catmull(points, samples=6):
    pts = [Vector(p) for p in points]
    ext = [pts[0] + (pts[0] - pts[1])] + pts + [pts[-1] + (pts[-1] - pts[-2])]
    res = []
    for i in range(len(pts) - 1):
        p0, p1, p2, p3 = ext[i], ext[i + 1], ext[i + 2], ext[i + 3]
        for s in range(samples):
            t = s / samples
            t2, t3 = t * t, t * t * t
            res.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2
                              + (-p0 + 3 * p1 - 3 * p2 + p3) * t3))
    res.append(pts[-1])
    return res


def pipe_smooth(name, waypoints, radius, mat, res=2, samples=6):
    return pipe(name, catmull(waypoints, samples), radius, mat, res=res)


def frame_at(origin, x_axis, y_axis, z_axis):
    return Matrix((
        (x_axis.x, y_axis.x, z_axis.x, origin.x),
        (x_axis.y, y_axis.y, z_axis.y, origin.y),
        (x_axis.z, y_axis.z, z_axis.z, origin.z),
        (0.0, 0.0, 0.0, 1.0),
    ))


def radial_frame(az_deg, z, r_surface, extra=0.0):
    az = radians(az_deg)
    radial = Vector((sin(az), -cos(az), 0.0))
    x_axis = Vector((cos(az), sin(az), 0.0))
    up = Vector((0.0, 0.0, 1.0))
    center = radial * (r_surface + extra) + Vector((0.0, 0.0, z))
    return frame_at(center, x_axis, up, radial), center, x_axis, up, radial


def place(o, frame, dx=0.0, dy=0.0, dz=0.0):
    o.matrix_world = frame @ Matrix.Translation((dx, dy, dz))
    return o


def rounded_rect_prism(name, w, h, depth, corner_r, mat, corner_seg=5, bevel=0.0, bevel_seg=2):
    r = max(0.002, min(corner_r, w / 2 - 1e-4, h / 2 - 1e-4))
    pts = []
    for cx, cy, a0 in ((w / 2 - r, h / 2 - r, 0.0), (-(w / 2 - r), h / 2 - r, 90.0),
                       (-(w / 2 - r), -(h / 2 - r), 180.0), (w / 2 - r, -(h / 2 - r), 270.0)):
        for i in range(corner_seg + 1):
            ang = radians(a0 + 90.0 * i / corner_seg)
            pts.append((cx + r * cos(ang), cy + r * sin(ang)))
    n = len(pts)
    verts = [(x, y, z) for z in (-depth / 2, depth / 2) for x, y in pts]
    faces = [tuple(range(n - 1, -1, -1)), tuple(n + i for i in range(n))]
    for i in range(n):
        j = (i + 1) % n
        faces.append((i, j, n + j, n + i))
    o = mesh_obj(name, verts, faces, mat, smooth=False)
    if bevel > 0:
        md = o.modifiers.new('Machined edges', 'BEVEL')
        md.width = min(bevel, depth * 0.30, corner_r * 0.45)
        md.segments = bevel_seg
    return o


def local_text(label, frame, dx, dy, dz, size, mat, extrude=0.0008):
    data = b.data.curves.new('Stencil', 'FONT')
    data.body = label
    data.size = size
    data.align_x = 'CENTER'
    data.align_y = 'CENTER'
    data.extrude = extrude
    data.resolution_u = 3
    o = b.data.objects.new('ID ' + label, data)
    group.objects.link(o)
    o.matrix_world = frame @ Matrix.Translation((dx, dy, dz))
    data.materials.append(mat)
    return o


def box_at(name, a, r, z, w, depth, h, mat, bevel=0.008, segments=2):
    v = [(x * w / 2, y * depth / 2, t * h / 2) for t in (-1, 1) for x, y in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
    f = [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i) for i in range(4)]
    o = mesh_obj(name, v, f, mat, loc=point(a, r, z), rot=(0, 0, a), smooth=False)
    if bevel > 0:
        md = o.modifiers.new('Machined edges', 'BEVEL')
        md.width = min(bevel, w * 0.35, depth * 0.35, h * 0.35)
        md.segments = segments
    return o


def radial_disc(name, a, r_face, z, rad, depth, mat, n=24, dx=0.0, dz=0.0):
    c = Vector(point(a, r_face + depth / 2, z)) + tangent(a) * dx + Vector((0, 0, dz))
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=c, rot=(pi / 2, 0, a))


def radial_hex(name, a, r_face, z, rad, depth, mat, dx=0.0, dz=0.0):
    c = Vector(point(a, r_face + depth / 2, z)) + tangent(a) * dx + Vector((0, 0, dz))
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=c, rot=(pi / 2, 0, a), smooth=False)


def axial_bolt(name, a, r, z_base, sign=1, rad=0.022, h=0.028, mat=STEEL):
    lathe(name + ' washer', disc_profile(rad * 1.22, 0.004, 0.001), DARK, n=16, loc=point(a, r, z_base + sign * 0.002))
    prof = [(0.0, -h / 2), (rad, -h / 2), (rad, h / 2), (0.0, h / 2)]
    lathe(name, prof, mat, n=6, loc=point(a, r, z_base + sign * (0.004 + h / 2)), smooth=False)


# ----------------------------------------------------------------------------
# Fairing outer mold line
# ----------------------------------------------------------------------------
R_BARREL = 1.200
Z_BARREL_TOP = 0.550
RING_BOTTOM = -1.668
GAP_HALF = 0.004


def nose_r(z):
    # Von Karman nose, truncated at x_tip so the flat tip sits exactly at z=1.700.
    x_tip = 0.020
    if z <= Z_BARREL_TOP:
        return R_BARREL
    if z >= TOP_Z:
        z = TOP_Z
    x = x_tip + (1.0 - x_tip) * (TOP_Z - z) / (TOP_Z - Z_BARREL_TOP)
    x = max(0.0, min(1.0, x))
    th = acos(max(-1.0, min(1.0, 1.0 - 2.0 * x)))
    r = (R_BARREL / sqrt(pi)) * sqrt(max(1e-10, th - 0.5 * sin(2.0 * th)))
    return min(R_BARREL, r)


def outer_r(z):
    if z <= Z_BARREL_TOP:
        return R_BARREL
    return nose_r(z)


def build_half_profiles():
    nose_z = [1.700, 1.690, 1.672, 1.642, 1.600, 1.548, 1.485, 1.412, 1.330,
              1.240, 1.145, 1.050, 0.955, 0.865, 0.780, 0.705, 0.640, 0.590, Z_BARREL_TOP]
    nose_pts = [(nose_r(z), z) for z in nose_z]
    outer = nose_pts + [(R_BARREL, z) for z in (0.55, 0.30, 0.0, -0.35, -0.75, -1.15, -1.42, -1.56)]
    outer += [(1.225, -1.630), (1.242, -1.654), (1.242, RING_BOTTOM)]
    inner = [(1.140, RING_BOTTOM), (1.140, -1.620), (1.166, -1.560), (1.166, -1.420)]
    inner += [(1.166, z) for z in (-1.15, -0.75, -0.35, 0.0, 0.30, 0.55)]
    inner_nose = [(max(0.046, r - 0.038), z) for r, z in reversed(nose_pts)]
    inner_nose[-1] = (0.166, 0.590)  # blend into barrel inner radius
    return outer + inner + inner_nose


def build_shells():
    profile = build_half_profiles()
    half_shell('Fairing shell right (+X)', profile, 'right', GAP_HALF, nseg=52, mat=CERAMIC, sharp=0.58)
    half_shell('Fairing shell left (-X)', profile, 'left', GAP_HALF, nseg=52, mat=CERAMIC, sharp=0.58)

    # Acoustic blanket inner liner on the barrel (visible through base opening / split gap).
    liner_profile = [(1.153, -1.42), (1.166, -1.42), (1.166, 0.55), (1.153, 0.55)]
    half_shell('Acoustic liner right', liner_profile, 'right', GAP_HALF, nseg=44, mat=ACOUSTIC, sharp=0.55)
    half_shell('Acoustic liner left', liner_profile, 'left', GAP_HALF, nseg=44, mat=ACOUSTIC, sharp=0.55)
    # A few circumferential retainer straps over the blanket.
    for zc in (-1.10, -0.45, 0.20):
        for side, a0, a1 in (('right', 0.03, pi - 0.03), ('left', pi + 0.03, 2 * pi - 0.03)):
            profile_strap = [(1.150, zc - 0.012), (1.158, zc - 0.012), (1.158, zc + 0.012), (1.150, zc + 0.012)]
            # use an arc sweep via half_shell strips by building a tiny closed ring profile on the inner wall
            half_shell(f'Acoustic retainer {zc:.2f} {side}', profile_strap, side, GAP_HALF, nseg=40, mat=ANOD, sharp=0.35)

    # Nose tip cap (covers the small truncation opening; lightning/rain cap).
    lathe('Fairing tip cap',
          [(0.0, 1.700), (0.046, 1.697), (0.079, 1.688), (0.099, 1.676), (0.108, 1.662),
           (0.108, 1.646), (0.0, 1.646)], AL, n=48, sharp=0.40)


def build_base_hardware():
    # 32 base bolts; bolt heads end exactly at z=-1.700.
    for i, a in enumerate(angles(32, radians(5.625))):
        axial_bolt(f'Fairing base bolt {i + 1:02d}', a, 1.185, RING_BOTTOM, sign=-1, rad=0.022, h=0.028, mat=STEEL)

    # Four aft hinge/pivot fittings (two per half, near the seams).
    for i, az in enumerate((7.0, 173.0, 187.0, 353.0), start=1):
        a = radians(az)
        box_at(f'Base hinge bracket {i}', a, 1.205, -1.575, 0.110, 0.066, 0.100, TITAN, bevel=0.010)
        pin_c = Vector(point(a, 1.208, -1.575)) + tangent(a) * 0.0
        # hinge pin along the local tangent
        t = tangent(a)
        p1 = pin_c - t * 0.085
        p2 = pin_c + t * 0.085
        d = (p2 - p1)
        pin = lathe(f'Base hinge pin {i}', disc_profile(0.018, d.length, 0.004), STEEL, n=20, loc=(p1 + p2) * 0.5)
        pin.rotation_euler = d.to_track_quat('Z', 'Y').to_euler()
        for s in (-1, 1):
            radial_hex(f'Base hinge bracket bolt {i} {s:+d}', a, 1.238, -1.575, 0.010, 0.004, DARK, dx=s * 0.036)

    # Four base separation pusher / latch brackets.
    for i, az in enumerate((68.0, 112.0, 248.0, 292.0), start=1):
        a = radians(az)
        box_at(f'Base pusher bracket {i}', a, 1.205, -1.583, 0.082, 0.062, 0.088, TITAN, bevel=0.009)
        radial_disc(f'Base pusher cap {i}', a, 1.236, -1.583, 0.025, 0.012, AL, n=20)
        radial_hex(f'Base pusher centre {i}', a, 1.248, -1.583, 0.009, 0.0018, DARK)


def build_seam_covers():
    # Longitudinal frangible-joint cover rails along front (az 0) and back (az 180) seams.
    zs = [-1.53, -1.42, -1.15, -0.80, -0.45, -0.10, 0.25, 0.52, 0.62, 0.80, 1.00, 1.20, 1.38, 1.52, 1.60]
    for tag, az in (('front', 0.0), ('back', 180.0)):
        wp = [cyl(az, outer_r(z) + 0.011, z) for z in zs]
        pipe_smooth(f'{tag.title()} separation seam cover', wp, 0.0125, ANOD, res=3, samples=5)
        # End shoe at the top and bottom.
        for zc in (-1.55, 1.60):
            box_at(f'{tag.title()} seam end shoe {zc:+.2f}', radians(az), outer_r(zc) + 0.010, zc, 0.060, 0.030, 0.045, TITAN, bevel=0.006)
        # Rail fasteners along the cylindrical barrel.
        for k, zc in enumerate((-1.38, -1.08, -0.78, -0.48, -0.18, 0.12, 0.40)):
            radial_hex(f'{tag.title()} seam fastener {k + 1}', radians(az), 1.211, zc, 0.010, 0.008, STEEL)

    # Lightning diverter strips: 4 thin bronze strips from nose to lower barrel.
    zs_ld = [1.58, 1.48, 1.36, 1.22, 1.06, 0.90, 0.75, 0.62, 0.54, 0.30, 0.0, -0.45, -0.95, -1.38]
    for i, az in enumerate((40.0, 140.0, 220.0, 320.0), start=1):
        wp = [cyl(az, outer_r(z) + 0.0035, z) for z in zs_ld]
        pipe_smooth(f'Lightning diverter {i}', wp, 0.0048, BRASS, res=1, samples=5)


def build_access_and_vents():
    # Two large bolted access doors on the barrel (right half and left half).
    for idx, (side, az, zc, w, h) in enumerate((('right', 62.0, -0.82, 0.27, 0.33), ('left', 240.0, -0.56, 0.25, 0.31)), start=1):
        F, center, x, y, n = radial_frame(az, zc, R_BARREL, extra=-0.002)
        frame_plate = rounded_rect_prism(f'Access door {idx} frame', w + 0.055, h + 0.055, 0.022, 0.036, TITAN, bevel=0.007)
        place(frame_plate, F)
        door = rounded_rect_prism(f'Access door {idx} leaf', w, h, 0.034, 0.028, CERAMIC, bevel=0.008)
        place(door, F, dz=0.004)
        for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
            bolt = lathe(f'Access door {idx} bolt {k + 1}', disc_profile(0.010, 0.012, 0.002), STEEL, n=6, smooth=False)
            place(bolt, F, dx=sx * (w / 2 - 0.018), dy=sy * (h / 2 - 0.018), dz=0.018)
        handle = rounded_rect_prism(f'Access door {idx} handle', 0.070, 0.026, 0.018, 0.010, ANOD, bevel=0.004)
        place(handle, F, dx=0.0, dy=-h * 0.26, dz=0.030)
        hinge = rounded_rect_prism(f'Access door {idx} hinge', 0.032, h * 0.62, 0.028, 0.010, TITAN, bevel=0.005)
        place(hinge, F, dx=-w / 2 - 0.018, dy=0.0, dz=0.024)

    # Two circular vent / purge ports with bolt rings.
    for idx, (az, zc) in enumerate(((92.0, 0.06), (268.0, -1.06)), start=1):
        F, center, x, y, n = radial_frame(az, zc, R_BARREL, extra=-0.002)
        housing = lathe(f'Vent port {idx} housing', disc_profile(0.088, 0.036, 0.010), TITAN, n=28)
        place(housing, F, dz=0.004)
        insert = lathe(f'Vent port {idx} insert', disc_profile(0.058, 0.044, 0.006), DARK, n=24)
        place(insert, F, dz=0.006)
        core = lathe(f'Vent port {idx} screen', disc_profile(0.036, 0.050, 0.005), ANOD, n=20)
        place(core, F, dz=0.008)
        for k, ang in enumerate(angles(6, 0.0)):
            bolt = lathe(f'Vent port {idx} bolt {k + 1}', disc_profile(0.0085, 0.012, 0.002), STEEL, n=6, smooth=False)
            place(bolt, F, dx=0.072 * cos(ang), dy=0.072 * sin(ang), dz=0.020)

    # Data plate on the right half between door and base.
    Fp, *_ = radial_frame(25.0, -1.20, R_BARREL, extra=0.002)
    plate = rounded_rect_prism('Fairing data plate', 0.330, 0.078, 0.026, 0.016, ANOD, bevel=0.005)
    place(plate, Fp)
    local_text('PAYLOAD FAIRING', Fp, 0.0, 0.006, 0.0142, 0.0265, WHITE, extrude=0.0007)
    strip = rounded_rect_prism('Fairing data plate strip', 0.080, 0.013, 0.007, 0.004, AMBER, bevel=0.001)
    place(strip, Fp, dy=-0.026, dz=0.0145)
    for k, sx in enumerate((-1, 1)):
        bolt = lathe(f'Fairing data plate bolt {k + 1}', disc_profile(0.008, 0.010, 0.002), STEEL, n=6, smooth=False)
        place(bolt, Fp, dx=sx * 0.146, dy=0.0, dz=0.016)

    # Small painted "NO STEP" strip and orientation arrow via geometric text near the nose/barrel joint.
    Fn, *_ = radial_frame(305.0, 0.38, R_BARREL, extra=0.001)
    arrow = rounded_rect_prism('Orientation arrow shaft', 0.036, 0.120, 0.008, 0.006, AMBER, bevel=0.001)
    place(arrow, Fn, dy=-0.030, dz=0.005)
    head = rounded_rect_prism('Orientation arrow head', 0.090, 0.045, 0.008, 0.012, AMBER, bevel=0.001)
    place(head, Fn, dy=0.050, dz=0.005)


def build_all():
    build_shells()
    build_base_hardware()
    build_seam_covers()
    build_access_and_vents()


# ----------------------------------------------------------------------------
# Bake, validate, export
# ----------------------------------------------------------------------------
edit = b.data.collections.new('EDIT  fairing_m')
scene.collection.children.link(edit)
group = edit
build_all()
b.context.view_layer.update()
deps = b.context.evaluated_depsgraph_get()
component_count = len([o for o in edit.objects if o.type in {'MESH', 'CURVE', 'FONT'}])
copies = []
for obj in list(edit.objects):
    if obj.type not in {'MESH', 'CURVE', 'FONT'}:
        continue
    me = b.data.meshes.new_from_object(obj.evaluated_get(deps), depsgraph=deps)
    co = b.data.objects.new('Bake', me)
    scene.collection.objects.link(co)
    me.transform(obj.matrix_world)
    copies.append(co)
b.ops.object.select_all(action='DESELECT')
for co in copies:
    co.select_set(True)
b.context.view_layer.objects.active = copies[0]
b.ops.object.join()
merged = copies[0]
merged.name = PART_ID
merged.data.name = PART_ID
merged['part_id'] = PART_ID
merged['height_m'] = H
merged['diameter_m'] = W
b.ops.object.mode_set(mode='EDIT')
b.ops.mesh.select_all(action='SELECT')
b.ops.uv.smart_project(angle_limit=radians(58.0), island_margin=0.002, scale_to_bounds=True)
b.ops.object.mode_set(mode='OBJECT')
b.context.view_layer.update()
verts_w = [merged.matrix_world @ v.co for v in merged.data.vertices]
min_z = min(v.z for v in verts_w)
max_z = max(v.z for v in verts_w)
max_r = max(sqrt(v.x * v.x + v.y * v.y) for v in verts_w)
assert abs(min_z - BOT_Z) < 0.0005 and abs(max_z - TOP_Z) < 0.0005, (min_z, max_z)
assert max_r <= W / 2 + 0.0005, max_r
merged.data.calc_loop_triangles()
tris = len(merged.data.loop_triangles)
slots = [m.name for m in merged.data.materials]
print('MERGED', PART_ID, 'components', component_count, 'verts', len(verts_w), 'tris', tris,
      'max_r', round(max_r, 5), 'z', round(min_z, 5), round(max_z, 5), 'slots', slots, flush=True)

edit.hide_render = True
edit.hide_viewport = True


def export_glb(path):
    b.ops.object.select_all(action='DESELECT')
    merged.select_set(True)
    b.context.view_layer.objects.active = merged
    b.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True,
                            export_yup=True, export_extras=True, export_animations=False,
                            export_tangents=True)


export_glb(out / (PART_ID + '.glb'))
scale = Matrix.Diagonal((W, D, H, 1.0))
merged.data.transform(scale.inverted())
b.context.view_layer.update()
b.ops.export_scene.fbx(filepath=str(out / ('SM_' + PART_ID + '.fbx')), use_selection=True, object_types={'MESH'},
                       apply_unit_scale=True, apply_scale_options='FBX_SCALE_UNITS',
                       axis_forward='-Y', axis_up='Z', mesh_smooth_type='FACE', bake_anim=False)
merged.data.transform(scale)
b.context.view_layer.update()

mechanisms = {
    'schema': 'cosmfoundry.mechanisms',
    'schema_version': 1,
    'part_id': PART_ID,
    'designation': 'MB-X3-FAI-FAIRING-F25-A',
    'variant': 'F25',
    'archetype': 'two-piece payload fairing with longitudinal frangible-joint seam and aft hinges/pushers',
    'asset_glb': PART_ID + '.glb',
    'units': 'metres',
    'axes': {'up': '+Z', 'nose': '+Z', 'base': '-Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'top_node_m': [0.0, 0.0, TOP_Z],
    'bottom_node_m': [0.0, 0.0, BOT_Z],
    'outer_mold_line': {
        'barrel_radius_m': R_BARREL, 'barrel_z_m': [-1.660, Z_BARREL_TOP],
        'nose_type': 'von Karman ogive', 'nose_z_m': [Z_BARREL_TOP, 1.700],
        'nose_tip_flat_radius_m': round(nose_r(TOP_Z), 4),
        'base_ring_radius_m': 1.242, 'base_ring_bottom_z_m': RING_BOTTOM,
    },
    'split': {
        'plane': 'X=0', 'gap_m': GAP_HALF * 2.0, 'seams': ['front az 0 deg', 'back az 180 deg'],
        'halves': ['right (+X)', 'left (-X)'],
        'hinge_axis': 'tangent at base ring, z=-1.575',
    },
    'separation_system': {
        'longitudinal_frangible_joint_covers': 2,
        'aft_hinges': 4, 'hinge_azimuth_deg': [7.0, 173.0, 187.0, 353.0],
        'separation_pushers': 4, 'pusher_azimuth_deg': [68.0, 112.0, 248.0, 292.0],
        'base_bolts': 32,
    },
    'main_components': [
        {'key': 'split_halves', 'description': 'Right/left ceramic-white shells (von Karman nose + 1.20 m barrel + 1.242 m base ring), 8 mm split gap'},
        {'key': 'acoustic_liner', 'description': 'Inner amber acoustic blanket on barrel with 3 retainer straps per half'},
        {'key': 'tip_cap', 'description': 'Al-Li nose tip cap with 6 screws'},
        {'key': 'base_hardware', 'description': '32 base bolts (heads at z=-1.700), 4 hinge brackets/pins, 4 pusher brackets'},
        {'key': 'seam_covers', 'description': 'Front/back longitudinal separation seam covers with fasteners; 4 lightning diverter strips'},
        {'key': 'doors_and_vents', 'description': '2 bolted access doors, 2 circular vent/purge ports, data plate, orientation arrow'},
    ],
    'statistics': {'triangles': tris, 'vertices': len(verts_w), 'material_slots': slots,
                   'max_radius_m': round(max_r, 6), 'z_min_m': round(min_z, 6), 'z_max_m': round(max_z, 6),
                   'editable_components': component_count},
}
(out / 'mechanisms.json').write_text(json.dumps(mechanisms, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')

# ----------------------------------------------------------------------------
# Studio, renders, save
# ----------------------------------------------------------------------------
studio = b.data.collections.new('Studio')
scene.collection.children.link(studio)


def studio_obj(name, data, loc=(0, 0, 0)):
    o = b.data.objects.new(name, data)
    studio.objects.link(o)
    o.location = loc
    return o


def area_light(name, xyz, power, size, color, target=(0, 0, 0)):
    data = b.data.lights.new(name, 'AREA')
    data.energy = power
    data.shape = 'DISK'
    data.size = size
    data.color = color
    o = studio_obj(name, data, xyz)
    o.rotation_euler = (Vector(target) - o.location).to_track_quat('-Z', 'Y').to_euler()
    return o


area_light('Key softbox', (-4.2, -5.8, 5.2), 1150, 4.8, (1.0, 0.90, 0.78), target=(0, 0, 0.3))
area_light('Cool rim', (4.6, 3.2, 4.2), 1450, 4.0, (0.62, 0.78, 1.0), target=(0, 0, 0.3))
area_light('Front fill', (2.0, -6.2, 0.4), 460, 3.8, (0.86, 0.91, 1.0), target=(0, 0, 0.0))
area_light('Low kicker', (-4.2, -2.8, -2.5), 420, 3.3, (0.80, 0.87, 1.0), target=(0, 0, -0.6))
area_light('Top fill', (0.8, -1.2, 5.6), 380, 3.0, (1.0, 0.93, 0.82), target=(0, 0, 1.0))
area_light('Rear fill', (-4.4, 7.6, 3.4), 760, 4.0, (0.92, 0.94, 1.0), target=(0, 0, 0.2))

floor_mesh = b.data.meshes.new('Studio floor')
floor_mesh.from_pydata([(-30, -30, 0), (30, -30, 0), (30, 30, 0), (-30, 30, 0)], [], [(0, 1, 2, 3)])
floor_mat = material('Studio.Floor', (0.013, 0.018, 0.026), 0.0, 0.86)
floor_mesh.materials.append(floor_mat)
floor = studio_obj('Studio floor', floor_mesh, (0, 0, -1.701))

cam_data = b.data.cameras.new('Studio camera')
cam = studio_obj('Studio camera', cam_data)
scene.camera = cam
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = 'PNG'
scene.render.film_transparent = False
scene.render.image_settings.color_mode = 'RGB'


def pose(xyz, target, lens, w, h):
    cam.location = xyz
    cam.rotation_euler = (Vector(target) - cam.location).to_track_quat('-Z', 'Y').to_euler()
    cam.data.lens = lens
    scene.render.resolution_x = w
    scene.render.resolution_y = h


def render(name):
    scene.render.filepath = str(out / (name + '.png'))
    b.ops.render.render(write_still=True)


pose((4.55, -8.10, 2.75), (0.0, 0.0, 0.02), 60.0, 1300, 1500)
render('fairing_m')
pose((2.55, -4.35, 1.30), (0.0, -0.35, -1.12), 62.0, 1400, 1100)
render('fairing_m_base')
pose((2.10, -4.70, 2.55), (0.0, -0.15, 0.92), 64.0, 1300, 1200)
render('fairing_m_nose')
pose((-4.60, 7.90, 2.50), (0.0, 0.0, 0.04), 58.0, 1300, 1500)
floor.hide_render = True
render('fairing_m_rear')

b.context.preferences.filepaths.save_version = 0
b.ops.wm.save_as_mainfile(filepath=str(out / 'fairing_m.blend'), compress=True)
print('DONE', out, flush=True)
