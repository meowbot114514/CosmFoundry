"""Build realistic nose_cone_l (2.5 m x 4.0 m hollow von Karman nose cone, M1 #6).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_nose_cone_l_real.py -- Art/CF25R/nose_cone_l

Envelope: 2.5 m base diameter x 4.0 m high, origin at centre, +Z = tip, -Z = open
base. The aerodynamic outer mould line is a parametric von Karman (LV-Haack)
ogive closed by a titanium tip cap; the base is an open composite shell with a
bolted Al-Li interface ring, internal ring frames, gussets and a dark liner.
"""
import bpy as b
import bmesh
import json
import math
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt, acos
from mathutils import Vector, Matrix

out = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
out.mkdir(parents=True, exist_ok=True)
PART_ID = 'nose_cone_l'
W, D, H = 2.5, 2.5, 4.0
TOP_Z, BOT_Z = H / 2.0, -H / 2.0

R_BASE = 1.25          # nominal OML base radius at z = -2.000
WALL_T = 0.036         # composite sandwich wall thickness
SHELL_BASE_Z = -1.84   # hidden inside the base interface ring
SHELL_TOP_Z = 1.900    # hidden under the titanium tip cap
RING_BOT = -2.000
RING_TOP = -1.800
RING_IN = 1.185
RING_OUT = 1.2405
LINER_INSET = 0.0030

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
scene.world = b.data.worlds.new('Nose Cone Studio World')
scene.world.use_nodes = True
scene.world.node_tree.nodes['Background'].inputs[0].default_value = (0.022, 0.028, 0.040, 1.0)
scene.world.node_tree.nodes['Background'].inputs[1].default_value = 0.55

# ----------------------------------------------------------------------------
# Materials (7 slots)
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


CERAMIC = material('MB.CeramicWhite', (0.585, 0.570, 0.525), 0.08, 0.40)
AL = material('MB.AlLithium2195', (0.415, 0.445, 0.425), 0.86, 0.38)
TITAN = material('MB.Titanium6Al4V', (0.31, 0.33, 0.36), 0.82, 0.40)
ANOD = material('MB.AlAnodized7075', (0.105, 0.130, 0.165), 0.62, 0.42)
STEEL = material('MB.Steel17-7', (0.58, 0.60, 0.63), 0.92, 0.25)
BRASS = material('MB.Brass', (0.62, 0.44, 0.16), 0.86, 0.30)
DARK = material('MB.Gunmetal', (0.036, 0.042, 0.052), 0.72, 0.33)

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


def lathe(name, profile, mat, n=128, loc=(0, 0, 0), rot=None, smooth=True, sharp=0.50):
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


def disc_profile(rad, depth, chamfer=0.0025):
    c = min(chamfer, depth * 0.25, rad * 0.2)
    return [(0.0, -depth / 2), (rad - c, -depth / 2), (rad, -depth / 2 + c),
            (rad, depth / 2 - c), (rad - c, depth / 2), (0.0, depth / 2)]


def rod(name, p1, p2, rad, mat, n=20, chamfer=0.003):
    p1 = Vector(p1)
    p2 = Vector(p2)
    d = p2 - p1
    if d.length < 1e-6:
        return None
    c = min(chamfer, d.length * 0.2, rad * 0.22)
    o = lathe(name, disc_profile(rad, d.length, c), mat, n=n, loc=(p1 + p2) * 0.5)
    o.rotation_euler = d.to_track_quat('Z', 'Y').to_euler()
    return o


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


def catmull(points, samples=8):
    pts = [Vector(p) for p in points]
    ext = [pts[0] + (pts[0] - pts[1])] + pts + [pts[-1] + (pts[-1] - pts[-2])]
    res = []
    for i in range(len(pts) - 1):
        p0, p1, p2, p3 = ext[i], ext[i + 1], ext[i + 2], ext[i + 3]
        for s in range(samples):
            t = s / samples
            t2 = t * t
            t3 = t2 * t
            res.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2
                              + (-p0 + 3 * p1 - 3 * p2 + p3) * t3))
    res.append(pts[-1])
    return res


def pipe_smooth(name, waypoints, radius, mat, res=1, samples=6):
    return pipe(name, catmull(waypoints, samples), radius, mat, res=res)


def box_at(name, a, r, z, w, depth, h, mat, bevel=0.007, segments=2):
    v = [(x * w / 2, y * depth / 2, t * h / 2) for t in (-1, 1) for x, y in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
    f = [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i) for i in range(4)]
    o = mesh_obj(name, v, f, mat, loc=point(a, r, z), rot=(0, 0, a), smooth=False)
    if bevel > 0:
        md = o.modifiers.new('Machined edges', 'BEVEL')
        md.width = min(bevel, w * 0.35, depth * 0.35, h * 0.35)
        md.segments = segments
    return o


def frame_at(origin, x_axis, y_axis, z_axis):
    return Matrix((
        (x_axis.x, y_axis.x, z_axis.x, origin.x),
        (x_axis.y, y_axis.y, z_axis.y, origin.y),
        (x_axis.z, y_axis.z, z_axis.z, origin.z),
        (0.0, 0.0, 0.0, 1.0),
    ))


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


def radial_disc(name, a, r_face, z, rad, depth, mat, n=20):
    c = Vector(point(a, r_face + depth / 2, z))
    return lathe(name, disc_profile(rad, depth, min(0.003, depth * 0.25)), mat, n=n, loc=c, rot=(pi / 2, 0, a))


def radial_hex(name, a, r_face, z, rad, depth, mat):
    c = Vector(point(a, r_face + depth / 2, z))
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=c, rot=(pi / 2, 0, a), smooth=False)


def axial_hex(name, a, r, z, rad, depth, mat):
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=point(a, r, z), smooth=False)


# ----------------------------------------------------------------------------
# Aerodynamic outer mould line: von Karman / LV-Haack ogive
# ----------------------------------------------------------------------------
def oml_r(z):
    x = max(0.0, min(1.0, (TOP_Z - z) / H))
    th = acos(max(-1.0, min(1.0, 1.0 - 2.0 * x)))
    return R_BASE * sqrt(max(0.0, (th - 0.5 * sin(2.0 * th)) / pi))


def oml_slope(z):
    e = 0.0008
    return (oml_r(z + e) - oml_r(z - e)) / (2.0 * e)


def oml_normal(az_deg, z):
    a = radians(az_deg)
    radial = Vector((sin(a), -cos(a), 0.0))
    return Vector((radial.x, radial.y, -oml_slope(z))).normalized()


def oml_frame(az_deg, z, extra=0.0):
    a = radians(az_deg)
    radial = Vector((sin(a), -cos(a), 0.0))
    x_axis = Vector((cos(a), sin(a), 0.0))
    normal = oml_normal(az_deg, z)
    center = Vector(point(a, oml_r(z), z)) + normal * extra
    y_axis = normal.cross(x_axis)
    return frame_at(center, x_axis, y_axis, normal), center, x_axis, y_axis, normal


def shell_inner_r(z):
    s = oml_slope(z)
    return oml_r(z) - WALL_T / sqrt(1.0 + s * s)


def cavity_radius(z):
    return shell_inner_r(z) - LINER_INSET


def place(o, frame, dx=0.0, dy=0.0, dz=0.0):
    o.matrix_world = frame @ Matrix.Translation((dx, dy, dz))
    return o


def oml_bolt(name, az, z, rad, depth, mat, n=8, extra=0.0):
    F, *_ = oml_frame(az, z, extra=extra)
    prof = [(0.0, 0.0), (rad, 0.0), (rad, depth * 0.55), (rad * 0.72, depth), (0.0, depth)]
    o = lathe(name, prof, mat, n=n, sharp=0.28)
    place(o, F)
    return o


def hoop_bead(name, zc, mat, h=0.014, protrude=0.0028):
    pts = [(oml_r(zc - h / 2) - 0.002, zc - h / 2),
           (oml_r(zc - h / 4) + protrude, zc - h / 4),
           (oml_r(zc + h / 4) + protrude, zc + h / 4),
           (oml_r(zc + h / 2) - 0.002, zc + h / 2)]
    return lathe(name, pts, mat, n=128, sharp=0.40)


# Sample stations from the tip (s/L small) to the base, denser near the tip.
X_SAMPLES = [0.025, 0.031, 0.039, 0.049, 0.062, 0.078, 0.098, 0.122, 0.150, 0.185,
             0.225, 0.270, 0.320, 0.380, 0.440, 0.500, 0.570, 0.640, 0.710, 0.770,
             0.830, 0.880, 0.915, 0.940, 0.960]
SHELL_ZS = sorted(TOP_Z - H * x for x in X_SAMPLES)
SHELL_ZS = [z for z in SHELL_ZS if SHELL_BASE_Z - 1e-6 <= z <= SHELL_TOP_Z + 1e-6]


# ----------------------------------------------------------------------------
# Shell + base interface ring
# ----------------------------------------------------------------------------
def build_shell():
    outer = [(oml_r(z), z) for z in SHELL_ZS]
    inner = [(shell_inner_r(z), z) for z in reversed(SHELL_ZS)]
    lathe('Composite outer shell', outer + inner, CERAMIC, n=128, sharp=0.55)

    # Dark inner acoustic / thermal liner covering the cavity wall.
    zs = [-1.835 + (1.860 + 1.835) * i / 26.0 for i in range(27)]
    lin_in = [(shell_inner_r(z) - LINER_INSET, z) for z in zs]
    lin_out = [(shell_inner_r(z) - 0.0002, z) for z in reversed(zs)]
    lathe('Inner thermal acoustic liner', lin_in + lin_out, DARK, n=112, sharp=0.50)


def build_base_ring():
    ring_prof = [(RING_IN, RING_BOT), (1.233, RING_BOT), (RING_OUT, -1.994),
                 (RING_OUT, RING_TOP), (RING_IN, RING_TOP)]
    lathe('Base interface ring', ring_prof, AL, n=128, sharp=0.40)

    # 36 radial captive bolts around the ring skirt.
    for i, a in enumerate(angles(36, 0.0)):
        radial_disc(f'Base ring washer {i + 1:02d}', a, 1.2360, -1.905, 0.0165, 0.0040, DARK, n=20)
        radial_hex(f'Base ring bolt {i + 1:02d}', a, 1.2400, -1.905, 0.0108, 0.0080, STEEL)

    # Four titanium hoist lugs with cross pins (within the 1.249 m radius).
    for i, az in enumerate((45.0, 135.0, 225.0, 315.0), start=1):
        a = radians(az)
        box_at(f'Hoist lug {i}', a, 1.235, -1.905, 0.092, 0.028, 0.096, TITAN, bevel=0.010, segments=2)
        c = cyl(az, 1.232, -1.905)
        t = tangent(a)
        rod(f'Hoist lug {i} pin', c - t * 0.060, c + t * 0.060, 0.0145, DARK, n=18, chamfer=0.003)

    # Eight anodized inspection marks between bolts on the ring skirt.
    for i, az in enumerate((22.5, 67.5, 112.5, 157.5, 202.5, 247.5, 292.5, 337.5), start=1):
        box_at(f'Base ring index {i}', radians(az), 1.240, -1.905, 0.030, 0.006, 0.056, ANOD,
               bevel=0.002, segments=1)


# ----------------------------------------------------------------------------
# Internal structure visible through the open base
# ----------------------------------------------------------------------------
def build_internals():
    frames = [(-1.74, 0.085, 0.095, 16), (-1.34, 0.075, 0.085, 16), (-0.90, 0.065, 0.075, 16)]
    for idx, (zc, depth, fh, nbolts) in enumerate(frames, start=1):
        r_wall = cavity_radius(zc)
        r_out = r_wall - 0.004
        r_in = r_out - depth
        web = 0.014
        flange_t = 0.016
        prof = [(r_in, zc - fh / 2), (r_in, zc - fh / 2 + flange_t),
                (r_out - web, zc - fh / 2 + flange_t), (r_out - web, zc + fh / 2),
                (r_out, zc + fh / 2), (r_out, zc - fh / 2)]
        lathe(f'Inner ring frame {idx}', prof, AL, n=112, sharp=0.40)
        r_bolt = r_in + (depth - web) * 0.55
        for k, a in enumerate(angles(nbolts, radians(11.25))):
            axial_hex(f'Inner ring frame {idx} bolt {k + 1:02d}', a, r_bolt,
                      zc - fh / 2 - 0.004, 0.0075, 0.0080, DARK)

    # Eight radial foundation gussets from the base ring toward the first frame.
    for i, az in enumerate((22.5, 67.5, 112.5, 157.5, 202.5, 247.5, 292.5, 337.5), start=1):
        box_at(f'Inner foundation gusset {i}', radians(az), 1.128, -1.715, 0.016, 0.140, 0.165,
               AL, bevel=0.004, segments=1)

    # Inner service conduit and clamps (visible from below at az ~205 deg).
    conduit_zs = (-1.795, -1.68, -1.55, -1.42, -1.28, -1.14, -1.00, -0.88)
    pts = [cyl(205.0, cavity_radius(z) - 0.036, z) for z in conduit_zs]
    pipe_smooth('Inner service conduit', pts, 0.013, BRASS, res=1, samples=6)
    for k, zc in enumerate((-1.62, -1.34, -1.08, -0.90), start=1):
        box_at(f'Inner conduit clamp {k}', radians(205.0), cavity_radius(zc) - 0.024, zc,
               0.055, 0.056, 0.028, ANOD, bevel=0.006, segments=1)
    box_at('Inner conduit junction box', radians(205.0), cavity_radius(-1.21) - 0.040, -1.21,
           0.095, 0.075, 0.130, ANOD, bevel=0.010, segments=2)


# ----------------------------------------------------------------------------
# Tip cap
# ----------------------------------------------------------------------------
def build_tip_cap():
    seal = [(oml_r(1.876) - 0.001, 1.876), (oml_r(1.879) + 0.0058, 1.879),
            (oml_r(1.883) + 0.0058, 1.883), (oml_r(1.886) - 0.001, 1.886)]
    lathe('Tip cap joint seal', seal, DARK, n=96, sharp=0.36)

    cap_prof = [(oml_r(z) + 0.0040, z) for z in
                (1.886, 1.897, 1.910, 1.925, 1.940, 1.953, 1.964, 1.974,
                 1.982, 1.988, 1.993, 1.996, 1.998)]
    cap_prof += [(0.0085, 1.9992), (0.0, 2.000), (0.0, 1.886)]
    lathe('Titanium tip cap', cap_prof, TITAN, n=96, sharp=0.45)
    # Six screws retaining the tip cap (oml_bolt axis follows the local normal).
    for i, az in enumerate((0.0, 60.0, 120.0, 180.0, 240.0, 300.0), start=1):
        oml_bolt(f'Tip cap screw {i}', az, 1.894, 0.0080, 0.0050, STEEL, n=6, extra=0.0062)


# ----------------------------------------------------------------------------
# Seams, fasteners, lightning strips
# ----------------------------------------------------------------------------
def build_seams_and_lightning():
    seam_zs = [-1.795, -1.60, -1.36, -1.08, -0.78, -0.46, -0.12, 0.22, 0.54,
               0.84, 1.10, 1.34, 1.54, 1.70, 1.80, 1.855]
    for i, az in enumerate((0.0, 45.0, 90.0, 135.0, 180.0, 225.0, 270.0, 315.0), start=1):
        wp = [cyl(az, oml_r(z) + 0.0016, z) for z in seam_zs]
        pipe_smooth(f'Longitudinal panel seam {i}', wp, 0.0042, ANOD, res=1, samples=4)

    hoop_zs = (-0.72, -0.05, 0.48, 1.02, 1.48)
    for i, zc in enumerate(hoop_zs, start=1):
        hoop_bead(f'Hoop seam {i} z={zc:.2f}', zc, ANOD)
    # Flush fastener rows on three representative hoop seams.
    for zc in (-0.72, 0.48, 1.02):
        for k, a in enumerate(angles(24, radians(7.5))):
            oml_bolt(f'Hoop seam fastener z={zc:.2f} {k + 1:02d}', math.degrees(a), zc,
                     0.0080, 0.0038, STEEL, n=8, extra=0.0028)

    strip_zs = [1.900, 1.860, 1.800, 1.720, 1.620, 1.480, 1.300, 1.080, 0.820, 0.520,
                0.180, -0.180, -0.550, -0.920, -1.280, -1.600, -1.797]
    for i, az in enumerate((22.5, 112.5, 202.5, 292.5), start=1):
        wp = [cyl(az, oml_r(z) + 0.0035, z) for z in strip_zs]
        pipe_smooth(f'Lightning diverter strip {i}', wp, 0.0048, BRASS, res=1, samples=4)

    # Bonding straps bridging the base ring lip and the shell.
    for i, az in enumerate((22.5, 112.5, 202.5, 292.5), start=1):
        F, *_ = oml_frame(az, -1.730, extra=0.0008)
        strap = rounded_rect_prism(f'Base bonding strap {i}', 0.032, 0.130, 0.004, 0.006, BRASS, bevel=0.001)
        place(strap, F, dz=0.0045)
        for k, sy in enumerate((-1, 1)):
            b = lathe(f'Base bonding strap {i} screw {k + 1}', disc_profile(0.0060, 0.0060, 0.0012),
                      STEEL, n=6, smooth=False)
            place(b, F, dx=0.0, dy=sy * 0.046, dz=0.0090)


# ----------------------------------------------------------------------------
# Hatches, vents, static ports, raceway, data plate
# ----------------------------------------------------------------------------
def build_accessories():
    # Two bolted access hatches on the lower shell.
    hatches = ((102.0, -1.37, 0.28, 0.36), (247.0, -1.10, 0.24, 0.30))
    for idx, (az, zc, w, h) in enumerate(hatches, start=1):
        F, *_ = oml_frame(az, zc, extra=-0.008)
        frame_plate = rounded_rect_prism(f'Access hatch {idx} frame', w + 0.050, h + 0.050, 0.030,
                                         0.034, ANOD, bevel=0.006)
        place(frame_plate, F)
        door = rounded_rect_prism(f'Access hatch {idx} door', w, h, 0.032, 0.026, CERAMIC, bevel=0.007)
        place(door, F, dz=0.004)
        for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
            bolt = lathe(f'Access hatch {idx} screw {k + 1}', disc_profile(0.009, 0.010, 0.002),
                         STEEL, n=6, smooth=False)
            place(bolt, F, dx=sx * (w / 2 + 0.013), dy=sy * (h / 2 + 0.013), dz=0.019)
        handle = rounded_rect_prism(f'Access hatch {idx} handle', 0.068, 0.022, 0.012, 0.009,
                                    ANOD, bevel=0.003)
        place(handle, F, dx=0.0, dy=-h * 0.27, dz=0.027)
        hinge = rounded_rect_prism(f'Access hatch {idx} hinge', 0.030, h * 0.56, 0.024, 0.010,
                                   TITAN, bevel=0.005)
        place(hinge, F, dx=-w / 2 - 0.020, dy=0.0, dz=0.012)

    # Two circular purge / vent valve ports near the base.
    for idx, (az, zc) in enumerate(((157.5, -1.45), (248.0, -1.46)), start=1):
        F, *_ = oml_frame(az, zc, extra=-0.006)
        housing = lathe(f'Purge vent {idx} housing', disc_profile(0.076, 0.030, 0.006),
                        TITAN, n=32, sharp=0.35)
        place(housing, F, dz=0.004)
        core = lathe(f'Purge vent {idx} valve disc', disc_profile(0.050, 0.030, 0.004),
                     DARK, n=28, sharp=0.35)
        place(core, F, dz=0.017)
        hub = lathe(f'Purge vent {idx} hub', disc_profile(0.020, 0.026, 0.003),
                    ANOD, n=18, sharp=0.35)
        place(hub, F, dz=0.027)
        for k, ang in enumerate(angles(6, 0.0)):
            bolt = lathe(f'Purge vent {idx} bolt {k + 1}', disc_profile(0.008, 0.010, 0.002),
                         STEEL, n=6, smooth=False)
            place(bolt, F, dx=0.063 * cos(ang), dy=0.063 * sin(ang), dz=0.020)

    # Four flush static ports on the forward shell.
    for idx, (az, zc) in enumerate(((67.5, 0.82), (157.5, 0.82), (247.5, 0.82), (337.5, 0.82)), start=1):
        F, *_ = oml_frame(az, zc, extra=0.001)
        bezel = lathe(f'Static port {idx} bezel', disc_profile(0.036, 0.010, 0.003),
                      ANOD, n=24, sharp=0.35)
        place(bezel, F, dz=0.003)
        core = lathe(f'Static port {idx} orifice', disc_profile(0.018, 0.012, 0.002),
                     DARK, n=20, sharp=0.35)
        place(core, F, dz=0.005)
        for k, ang in enumerate(angles(4, radians(45.0))):
            bolt = lathe(f'Static port {idx} screw {k + 1}', disc_profile(0.005, 0.006, 0.001),
                         STEEL, n=6, smooth=False)
            place(bolt, F, dx=0.027 * cos(ang), dy=0.027 * sin(ang), dz=0.008)

    # External cable raceway at az 337.5 deg, following the OML slope.
    az = 337.5
    for k, zc in enumerate((-1.560, -1.400, -1.240, -1.080), start=1):
        F, *_ = oml_frame(az, zc, extra=-0.004)
        seg = rounded_rect_prism(f'Cable raceway segment {k}', 0.072, 0.225, 0.026, 0.013, ANOD, bevel=0.005)
        place(seg, F, dz=0.004)
    for k, zc in enumerate((-1.480, -1.320, -1.160), start=1):
        F, *_ = oml_frame(az, zc, extra=-0.005)
        strap = rounded_rect_prism(f'Cable raceway strap {k}', 0.090, 0.026, 0.034, 0.010, AL, bevel=0.004)
        place(strap, F, dz=0.004)
        for s, sx in enumerate((-1, 1)):
            bolt = lathe(f'Cable raceway strap {k} screw {s + 1}', disc_profile(0.006, 0.007, 0.001),
                         STEEL, n=6, smooth=False)
            place(bolt, F, dx=sx * 0.032, dy=0.0, dz=0.023)
    Fbox, *_ = oml_frame(az, -0.895, extra=-0.004)
    jbox = rounded_rect_prism('Cable raceway junction box', 0.125, 0.110, 0.040, 0.014, ANOD, bevel=0.007)
    place(jbox, Fbox, dz=0.006)
    for s, sx in enumerate((-1, 1)):
        bolt = lathe(f'Cable raceway junction screw {s + 1}', disc_profile(0.007, 0.009, 0.0015),
                     STEEL, n=6, smooth=False)
        place(bolt, Fbox, dx=sx * 0.040, dy=0.020, dz=0.030)
    grom = lathe('Cable raceway junction grommet', disc_profile(0.018, 0.014, 0.003), DARK, n=18, sharp=0.35)
    place(grom, Fbox, dx=0.0, dy=-0.030, dz=0.029)

    # Data plate on the lower shell (front-right, az 67.5 deg).
    Fp, *_ = oml_frame(67.5, -1.285, extra=-0.007)
    plate = rounded_rect_prism('Data plate', 0.340, 0.125, 0.020, 0.018, ANOD, bevel=0.005)
    place(plate, Fp)
    local_text('NOSE CONE', Fp, 0.0, 0.019, 0.0110, 0.046, CERAMIC, extrude=0.0007)
    local_text('NC-25/40', Fp, 0.0, -0.027, 0.0110, 0.024, CERAMIC, extrude=0.0006)
    for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
        bolt = lathe(f'Data plate screw {k + 1}', disc_profile(0.007, 0.008, 0.0015),
                     STEEL, n=6, smooth=False)
        place(bolt, Fp, dx=sx * 0.150, dy=sy * 0.044, dz=0.013)

    # Stencilled handling warning above the plate.
    Fn, *_ = oml_frame(67.5, -0.30, extra=0.0018)
    local_text('NO STEP', Fn, 0.0, 0.0, 0.0, 0.036, ANOD, extrude=0.0006)


def build_all():
    build_shell()
    build_base_ring()
    build_internals()
    build_tip_cap()
    build_seams_and_lightning()
    build_accessories()


# ----------------------------------------------------------------------------
# Bake, validate, export
# ----------------------------------------------------------------------------
edit = b.data.collections.new('EDIT  nose_cone_l')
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
assert abs(min_z - BOT_Z) < 0.0004 and abs(max_z - TOP_Z) < 0.0004, (min_z, max_z)
assert max_r <= W / 2 + 0.0004, max_r
assert max_r >= 1.245, max_r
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

profile_samples = [[round(z, 4), round(oml_r(z), 4)] for z in
                   (-1.80, -1.50, -1.00, -0.50, 0.00, 0.50, 1.00, 1.50, 1.80, 1.90)]
mechanisms = {
    'schema': 'cosmfoundry.mechanisms',
    'schema_version': 1,
    'part_id': PART_ID,
    'designation': 'MB-X3-AER-NOSECONE-LG-A',
    'variant': 'LG',
    'archetype': '2.5 m x 4.0 m hollow von Karman aerodynamic nose cone with bolted base interface ring',
    'asset_glb': PART_ID + '.glb',
    'units': 'metres',
    'axes': {'up': '+Z', 'tip': '+Z', 'base': '-Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'top_node_m': [0.0, 0.0, TOP_Z],
    'bottom_node_m': [0.0, 0.0, BOT_Z],
    'outer_mold_line': {
        'profile_type': 'von Karman (LV-Haack)',
        'length_m': H,
        'base_radius_m': R_BASE,
        'fineness_ratio': H / (2.0 * R_BASE),
        'wall_thickness_m': WALL_T,
        'shell_z_range_m': [SHELL_BASE_Z, SHELL_TOP_Z],
        'tip_apex_z_m': TOP_Z,
        'sample_points_m': profile_samples,
    },
    'base_interface': {
        'z_m': [RING_BOT, RING_TOP],
        'ring_height_m': RING_TOP - RING_BOT,
        'inner_radius_m': RING_IN,
        'outer_radius_m': RING_OUT,
        'radial_bolts': 36,
        'bolt_outer_radius_m': 1.248,
        'lifting_lugs': 4,
        'lug_azimuth_deg': [45.0, 135.0, 225.0, 315.0],
        'max_radius_m': 1.249,
    },
    'shell_structure': {
        'outer_skin': 'painted composite sandwich, 8 longitudinal seams + 5 hoop seams',
        'inner_liner': 'dark acoustic / thermal liner, 3.0 mm inset',
        'inner_ring_frames': 3,
        'ring_frame_z_m': [-1.74, -1.34, -0.90],
        'foundation_gussets': 8,
        'inner_service_conduit_azimuth_deg': 205.0,
        'longitudinal_seams': 8,
        'hoop_seams': 5,
        'access_hatches': [
            {'azimuth_deg': 102.0, 'z_m': -1.37, 'size_m': [0.28, 0.36]},
            {'azimuth_deg': 247.0, 'z_m': -1.10, 'size_m': [0.24, 0.30]},
        ],
    },
    'tip_cap': {
        'z_m': [1.876, 2.000],
        'material': 'titanium',
        'screws': 6,
        'lightning_diverter_strips': 4,
        'strip_azimuth_deg': [22.5, 112.5, 202.5, 292.5],
    },
    'ports': {
        'static_ports': 4,
        'static_azimuth_deg': [67.5, 157.5, 247.5, 337.5],
        'static_z_m': 0.82,
        'purge_vents': 2,
        'vent_positions': [
            {'azimuth_deg': 157.5, 'z_m': -1.45},
            {'azimuth_deg': 248.0, 'z_m': -1.46},
        ],
        'cable_raceway_azimuth_deg': 337.5,
        'data_plate_azimuth_deg': 67.5,
        'data_plate_z_m': -1.285,
    },
    'main_components': [
        {'key': 'outer_shell', 'description': '2.5 x 4.0 m von Karman ogive composite shell, 36 mm wall, 8 longitudinal + 5 hoop seams'},
        {'key': 'inner_liner', 'description': 'Dark acoustic/thermal liner inset 3 mm inside the cavity wall'},
        {'key': 'base_interface_ring', 'description': '0.20 m Al-Li ring, 36 radial bolts, 4 titanium hoist lugs with pins, 8 index marks'},
        {'key': 'internal_structure', 'description': '3 L-section ring frames with 16 bolts each, 8 foundation gussets, inner brass conduit + clamps + junction box'},
        {'key': 'tip_cap', 'description': 'Titanium tip cap with joint seal and 6 screws, closes the truncated tip to z=2.000'},
        {'key': 'surface_hardware', 'description': '2 bolted access hatches, 2 purge vents, 4 flush static ports, cable raceway + junction box, data plate and NO STEP stencil'},
        {'key': 'lightning_and_bonding', 'description': '4 brass lightning diverter strips from tip cap to base, 4 base bonding straps'},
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


area_light('Key softbox', (-4.2, -5.8, 4.8), 1250, 4.8, (1.0, 0.90, 0.78), target=(0, 0, 0.3))
area_light('Cool rim', (4.6, 3.4, 3.8), 1500, 4.0, (0.62, 0.78, 1.0), target=(0, 0, 0.3))
area_light('Front fill', (2.2, -6.6, 0.2), 520, 4.0, (0.86, 0.91, 1.0), target=(0, 0, 0))
area_light('Low kicker', (-4.2, -3.0, -2.8), 520, 3.4, (0.80, 0.87, 1.0), target=(0, 0, -0.6))
area_light('Top fill', (0.8, -1.0, 5.6), 460, 3.0, (1.0, 0.93, 0.82), target=(0, 0, 1.2))
area_light('Rear fill', (-4.4, 8.0, 3.4), 820, 4.0, (0.92, 0.94, 1.0), target=(0, 0, 0.3))
area_light('Cavity fill', (1.8, -4.6, -3.8), 780, 3.0, (0.90, 0.94, 1.0), target=(0, 0, -1.70))

floor_mesh = b.data.meshes.new('Studio floor')
floor_mesh.from_pydata([(-30, -30, 0), (30, -30, 0), (30, 30, 0), (-30, 30, 0)], [], [(0, 1, 2, 3)])
floor_mat = material('Studio.Floor', (0.013, 0.018, 0.026), 0.0, 0.86)
floor_mesh.materials.append(floor_mat)
floor = studio_obj('Studio floor', floor_mesh, (0, 0, -2.001))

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


pose((4.95, -8.20, 2.45), (0.0, 0.0, 0.10), 60.0, 1250, 1500)
render('nose_cone_l')
pose((-4.95, 8.20, 2.45), (0.0, 0.0, 0.10), 60.0, 1250, 1500)
render('nose_cone_l_rear')
pose((1.38, -2.46, 2.48), (0.0, 0.0, 1.60), 62.0, 1300, 1200)
render('nose_cone_l_tip')
pose((3.25, -1.10, -0.25), (0.98, -0.12, -1.20), 50.0, 1400, 1150)
render('nose_cone_l_detail')
floor.hide_render = True
pose((2.45, -4.75, -3.55), (0.0, 0.0, -1.72), 52.0, 1400, 1250)
render('nose_cone_l_base')

b.context.preferences.filepaths.save_version = 0
b.ops.wm.save_as_mainfile(filepath=str(out / 'nose_cone_l.blend'), compress=True)
print('DONE', out, flush=True)
