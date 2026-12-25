"""Build the realistic 2.5 m Marman clamp-band separation assembly (decoupler_m).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_decoupler_real.py -- Art/CF25R/decoupler_m

Design envelope: 2.5 m diameter x 0.45 m high, origin at centre, +Z up (revision B:
slimmed from the 0.80 m first build). Geometry is authored at the original 0.80 m
proportions and squashed in world Z by Z_SCALE = H / 0.80, so all radial details,
the split clamp band, CBOD and interface rings keep their diameters while the stack
height drops to a low-profile separation ring.
"""
import bpy as b
import bmesh
import json
import math
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt
from mathutils import Vector, Matrix

out = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
out.mkdir(parents=True, exist_ok=True)
PART_ID = 'decoupler_m'
W, D, H = 2.5, 2.5, 0.45
Z_SOURCE_H = 0.80
Z_SCALE = H / Z_SOURCE_H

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
scene.view_settings.exposure = -1.35  # diffuse-heavy matte palette needs lower studio exposure
scene.world = b.data.worlds.new('Studio World')
scene.world.use_nodes = True
scene.world.node_tree.nodes['Background'].inputs[0].default_value = (0.025, 0.032, 0.045, 1.0)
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


ALLI = material('MB.AlLithium2195', (0.56, 0.57, 0.56), 0, 0.82)
ANOD = material('MB.AlAnodized7075', (0.11, 0.135, 0.17), 0.05, 0.74)
STEEL = material('MB.Steel17-7', (0.62, 0.64, 0.67), 0.7, 0.65)
INCONEL = material('MB.Inconel718', (0.33, 0.27, 0.2), 0.75, 0.62)
TITAN = material('MB.Titanium6Al4V', (0.36, 0.38, 0.41), 0.25, 0.76)
DARK = material('MB.Gunmetal', (0.1, 0.105, 0.115), 0.05, 0.78)
CARBON = material('MB.Carbon', (0.018, 0.018, 0.02), 0, 0.76)
AMBER = material('MB.AmberAnodized', (0.78, 0.34, 0.025), 0.05, 0.68)
RED = material('MB.SafetyRed', (0.58, 0.035, 0.022), 0, 0.6)
WHITE = material('MB.MarkingWhite', (0.82, 0.8, 0.72), 0, 0.64)
COPPER = material('MB.CopperBraid', (0.52, 0.26, 0.1), 0.45, 0.66)
BRASS = material('MB.Brass', (0.62, 0.44, 0.16), 0.75, 0.55)

# ----------------------------------------------------------------------------
# Geometry helpers (all objects go into the active EDIT group)
# ----------------------------------------------------------------------------
group = None


def point(a, r, z):
    return (r * sin(a), -r * cos(a), z)


def tangent(a):
    return Vector((cos(a), sin(a), 0.0))


def angles(n, start=0.0):
    return [start + 2.0 * pi * i / n for i in range(n)]


def mirror_z(profile):
    return [(r, -z) for r, z in reversed(profile)]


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


def arc_solid(name, profile, a0, a1, nseg, mat):
    v = []
    m = len(profile)
    for i in range(nseg + 1):
        a = a0 + (a1 - a0) * i / nseg
        v.extend(point(a, r, z) for r, z in profile)
    f = []
    for i in range(nseg):
        b0 = i * m
        b1 = (i + 1) * m
        for j in range(m):
            k = (j + 1) % m
            f.append((b0 + j, b0 + k, b1 + k, b1 + j))
    f.append(tuple(range(m - 1, -1, -1)))
    f.append(tuple(nseg * m + j for j in range(m)))
    return mesh_obj(name, v, f, mat, smooth=True, sharp=0.48)


def box_at(name, a, r, z, w, depth, h, mat, bevel=0.007, segments=2, dx=0.0, dz=0.0):
    v = [(x * w / 2, y * depth / 2, t * h / 2) for t in (-1, 1) for x, y in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
    f = [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i) for i in range(4)]
    o = mesh_obj(name, v, f, mat, smooth=False)
    o.rotation_euler = (0.0, 0.0, a)
    loc = Vector(point(a, r, z)) + tangent(a) * dx + Vector((0, 0, dz))
    o.location = loc
    if bevel > 0:
        md = o.modifiers.new('Machined edges', 'BEVEL')
        md.width = min(bevel, w * 0.35, depth * 0.35, h * 0.35)
        md.segments = segments
    return o


def disc_profile(rad, depth, chamfer=0.0025):
    c = min(chamfer, depth * 0.25, rad * 0.2)
    return [(0.0, -depth / 2), (rad - c, -depth / 2), (rad, -depth / 2 + c),
            (rad, depth / 2 - c), (rad - c, depth / 2), (0.0, depth / 2)]


def axial_disc(name, a, r, z, rad, depth, mat, n=20):
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=point(a, r, z))


def hex_axial(name, a, r, z, rad, depth, mat):
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=point(a, r, z), smooth=False)


def radial_pos(a, r, z, dx=0.0, dz=0.0):
    return Vector(point(a, r, z)) + tangent(a) * dx + Vector((0.0, 0.0, dz))


def radial_disc(name, a, r_face, z, rad, depth, mat, n=20, dx=0.0, dz=0.0):
    loc = radial_pos(a, r_face + depth / 2, z, dx, dz)
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=loc, rot=(pi / 2, 0, a))


def radial_hex(name, a, r_face, z, rad, depth, mat, dx=0.0, dz=0.0):
    loc = radial_pos(a, r_face + depth / 2, z, dx, dz)
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=loc, rot=(pi / 2, 0, a), smooth=False)


def axial_bolt(name, a, r, z_base, sign=1, rad=0.024, h=0.014, mat=STEEL, washer=True):
    if washer:
        axial_disc(name + ' washer', a, r, z_base + sign * 0.002, rad * 1.22, 0.004, DARK, n=20)
    hex_axial(name, a, r, z_base + sign * (0.004 + h / 2), rad, h, mat)


def cylinder_z(name, a, r, z0, z1, rad, mat, n=24, chamfer=0.0025):
    return lathe(name, disc_profile(rad, z1 - z0, chamfer), mat, n=n, loc=point(a, r, (z0 + z1) / 2))


def cylinder_x(name, x, y, z, rad, length, mat, n=20):
    return lathe(name, disc_profile(rad, length, 0.002), mat, n=n, loc=(x, y, z), rot=(0.0, pi / 2, 0.0))


def radial_cylinder(name, a, r0, r1, z, rad, mat, n=20, dx=0.0, dz=0.0):
    loc = radial_pos(a, (r0 + r1) / 2, z, dx, dz)
    return lathe(name, disc_profile(rad, r1 - r0, 0.002), mat, n=n, loc=loc, rot=(pi / 2, 0, a))


def curve_pipe(name, pts, radius, mat, res=1):
    data = b.data.curves.new(name, 'CURVE')
    data.dimensions = '3D'
    data.bevel_depth = radius
    data.bevel_resolution = res
    data.use_fill_caps = True
    sp = data.splines.new('POLY')
    sp.points.add(len(pts) - 1)
    for p, v in zip(sp.points, pts):
        p.co = (*v, 1.0)
    o = b.data.objects.new(name, data)
    group.objects.link(o)
    data.materials.append(mat)
    return o


def helix(name, a, r, z0, z1, coil_r, wire_r, turns, mat, npts=128):
    cx, cy = point(a, r, 0.0)[:2]
    pts = []
    for i in range(npts + 1):
        t = i / npts
        ang = 2.0 * pi * turns * t
        pts.append((cx + coil_r * cos(ang), cy + coil_r * sin(ang), z0 + (z1 - z0) * t))
    return curve_pipe(name, pts, wire_r, mat)


def text_obj(label, a, r, z, size, mat, dx=0.0, dz=0.0, extrude=0.0008):
    data = b.data.curves.new('Stencil', 'FONT')
    data.body = label
    data.size = size
    data.align_x = 'CENTER'
    data.align_y = 'CENTER'
    data.extrude = extrude
    data.resolution_u = 3
    o = b.data.objects.new('ID ' + label, data)
    group.objects.link(o)
    loc = radial_pos(a, r, z, dx, dz)
    o.location = loc
    o.rotation_euler = (pi / 2, 0, a)
    data.materials.append(mat)
    return o


def plate_radial(name, a, r_face, z, w, h, label, text_size, plate_mat, text_mat, dx=0.0, dz=0.0):
    box_at(name + ' plate', a, r_face + 0.006, z, w, 0.012, h, plate_mat, bevel=0.003, segments=2, dx=dx, dz=dz)
    text_obj(label, a, r_face + 0.0128, z, text_size, text_mat, dx=dx, dz=dz)


# ----------------------------------------------------------------------------
# Profiles
# ----------------------------------------------------------------------------
TOP_FLANGE = [
    (1.055, 0.382), (1.225, 0.382), (1.242, 0.368), (1.242, 0.318),
    (1.225, 0.302), (1.085, 0.302), (1.065, 0.320), (1.055, 0.340),
]
BOTTOM_FLANGE = mirror_z(TOP_FLANGE)

UPPER_SHELL = [
    (1.005, 0.086), (1.165, 0.088), (1.150, 0.118), (1.135, 0.140),
    (1.135, 0.305), (1.105, 0.311), (1.005, 0.306),
]
LOWER_SHELL = mirror_z(UPPER_SHELL)

LOWER_RING = [
    (0.985, -0.002), (1.190, -0.002), (1.198, -0.010), (1.200, -0.020),
    (1.160, -0.060), (1.160, -0.074), (1.108, -0.092), (1.070, -0.092),
    (1.000, -0.086), (0.985, -0.070),
]
UPPER_RING = mirror_z(LOWER_RING)

SHOE_PROFILE = [
    (1.158, -0.070), (1.196, -0.030), (1.206, -0.006), (1.208, 0.0),
    (1.206, 0.006), (1.196, 0.030), (1.158, 0.070),
    (1.224, 0.070), (1.231, 0.062), (1.231, -0.062), (1.224, -0.070),
]
BAND_PROFILE = [
    (1.2240, -0.050), (1.2380, -0.050), (1.2400, -0.046),
    (1.2400, 0.046), (1.2380, 0.050), (1.2240, 0.050),
]

CBOD_A = 0.0  # front, -Y
BAND_GAP = radians(2.5)
SHOE_CENTERS = [radians(15.0 + 330.0 * k / 17.0) for k in range(18)]
CATCHER_ANGLES = [radians(22.5 + 45.0 * k) for k in range(8)]
SPRING_ANGLES = [radians(45.0 + 90.0 * k) for k in range(4)]
UMBILICAL_ANGLES = [radians(90.0), radians(270.0)]
GUIDE_ANGLES = [radians(0.0), radians(120.0), radians(240.0)]


# ----------------------------------------------------------------------------
# Component builders
# ----------------------------------------------------------------------------
def build_structure():
    # Interface mounting flanges + bolt circles.
    lathe('Upper mounting flange', TOP_FLANGE, ALLI, n=128, sharp=0.40)
    lathe('Lower mounting flange', BOTTOM_FLANGE, ALLI, n=128, sharp=0.40)
    for i, a in enumerate(angles(36, radians(5.0))):
        axial_bolt(f'Upper flange bolt {i + 1:02d}', a, 1.150, 0.382, sign=+1)
        axial_bolt(f'Lower flange bolt {i + 1:02d}', a, 1.150, -0.382, sign=-1)

    # Adapter housings.
    lathe('Upper adapter housing', UPPER_SHELL, ALLI, n=128, sharp=0.42)
    lathe('Lower adapter housing', LOWER_SHELL, ALLI, n=128, sharp=0.42)

    # External stringers on the straight barrel of each housing.
    for k in range(24):
        a = radians(7.5 + 15.0 * k)
        box_at(f'Upper stringer {k + 1:02d}', a, 1.147, 0.217, 0.024, 0.030, 0.168, ALLI, bevel=0.004, segments=1)
        box_at(f'Lower stringer {k + 1:02d}', a, 1.147, -0.217, 0.024, 0.030, 0.168, ALLI, bevel=0.004, segments=1)

    # Access covers with 4 fasteners each.
    for label, a, sign in (('Upper access cover', radians(255.0), +1), ('Lower access cover', radians(105.0), -1)):
        zc = sign * 0.215
        box_at(label, a, 1.142, zc, 0.112, 0.016, 0.122, ANOD, bevel=0.008, segments=2)
        for dx in (-0.038, 0.038):
            for dz in (-0.045, 0.045):
                radial_disc(label + ' gasket', a, 1.150, zc, 0.013, 0.003, DARK, n=16, dx=dx, dz=dz)
                radial_hex(label + ' screw', a, 1.153, zc, 0.0105, 0.006, STEEL, dx=dx, dz=dz)

    # Marman interface rings (separation plane at z=0; 4 mm locked gap).
    lathe('Upper interface ring', UPPER_RING, ALLI, n=160, sharp=0.38)
    lathe('Lower interface ring', LOWER_RING, ALLI, n=160, sharp=0.38)

    # Witness line around each interface ring shoulder (subtle machined band).
    for sign in (+1, -1):
        zc = sign * 0.068
        ring = [(1.1605, zc - 0.004), (1.1635, zc - 0.002), (1.1635, zc + 0.002), (1.1605, zc + 0.004)]
        # Only the very outside of the shoulder; keeps the profile readable without hiding the clamp.
        lathe(f'Interface ring machine line {sign:+d}', ring, TITAN, n=128, sharp=0.30)


def build_clamp_band():
    # Tension band: 355 degrees, with the opening hidden inside the CBOD housing.
    arc_solid('Clamp band', BAND_PROFILE, BAND_GAP, 2.0 * pi - BAND_GAP, 160, STEEL)
    # End reinforcement doublers at the band ends.
    for s, a in ((+1, BAND_GAP), (-1, 2.0 * pi - BAND_GAP)):
        box_at(f'Band end lug {s:+d}', a, 1.2265, 0.0, 0.060, 0.030, 0.112, INCONEL, bevel=0.006, segments=2)

    # Individual clamp shoes; each spans a sector and has a V-notch that bears on both ring lips.
    half = radians(7.1)
    for i, a in enumerate(SHOE_CENTERS):
        arc_solid(f'Clamp shoe {i + 1:02d}', SHOE_PROFILE, a - half, a + half, 4, TITAN)
        # Locating buttons on the exposed shoe shoulders (visible above/below the narrow tension band).
        radial_hex(f'Shoe button {i + 1:02d} a', a, 1.231, 0.0, 0.0085, 0.004, DARK, dz=0.060)
        radial_hex(f'Shoe button {i + 1:02d} b', a, 1.231, 0.0, 0.0085, 0.004, DARK, dz=-0.060)


def build_cbod():
    a = CBOD_A
    # Housing body sits over the band split, within the 1.25 m envelope.
    box_at('CBOD housing', a, 1.195, 0.0, 0.190, 0.082, 0.166, ANOD, bevel=0.014, segments=3)
    box_at('CBOD top guard', a, 1.193, 0.088, 0.150, 0.060, 0.012, TITAN, bevel=0.004, segments=2)
    box_at('CBOD bottom guard', a, 1.193, -0.088, 0.150, 0.060, 0.012, TITAN, bevel=0.004, segments=2)

    # Faceplate.
    box_at('CBOD faceplate', a, 1.239, 0.0, 0.158, 0.006, 0.126, STEEL, bevel=0.004, segments=2)
    for dx in (-0.061, 0.061):
        for dz in (-0.047, 0.047):
            radial_disc('CBOD faceplate washer', a, 1.242, 0.0, 0.012, 0.002, DARK, n=16, dx=dx, dz=dz)
            radial_hex('CBOD faceplate screw', a, 1.244, 0.0, 0.0085, 0.003, TITAN, dx=dx, dz=dz)

    # Redundant tension bolts running tangentially through band-end lugs and CBOD.
    for k, zc in enumerate((-0.029, 0.029)):
        cylinder_x(f'CBOD tension bolt {k + 1}', 0.0, -1.205, zc, 0.010, 0.250, INCONEL, n=20)
        for side in (-1, +1):
            radial_face_x = side * 0.104
            lathe_profile = disc_profile(0.021, 0.004, 0.001)
            # washer + hex nut, axis X
            lathe(f'CBOD tension washer {k + 1} {side:+d}', lathe_profile, DARK, n=20,
                  loc=(side * 0.100, -1.205, zc), rot=(0.0, pi / 2, 0.0))
            hex_prof = [(0.0, -0.008), (0.0195, -0.008), (0.0195, 0.008), (0.0, 0.008)]
            lathe(f'CBOD tension nut {k + 1} {side:+d}', hex_prof, STEEL, n=6,
                  loc=(side * 0.113, -1.205, zc), rot=(0.0, pi / 2, 0.0), smooth=False)

    # Flywheel and its centre fastener on the faceplate.
    radial_disc('CBOD flywheel', a, 1.242, 0.0, 0.038, 0.005, INCONEL, n=40)
    radial_disc('CBOD flywheel hub', a, 1.247, 0.0, 0.016, 0.0012, TITAN, n=24)
    radial_hex('CBOD flywheel centre bolt', a, 1.2482, 0.0, 0.0085, 0.0017, STEEL)

    # Flywheel lightening/arming holes (three dark recesses, non-boolean visual sockets).
    for k in range(4):
        ang = radians(45.0 + 90.0 * k)
        radial_disc(f'CBOD flywheel port {k + 1}', a, 1.247, 0.0, 0.0065, 0.0015, DARK,
                    n=14, dx=0.026 * cos(ang), dz=0.026 * sin(ang))

    # Restraining pin with red anodized flag, upper right of faceplate.
    radial_disc('CBOD pin boss', a, 1.242, 0.0, 0.016, 0.003, TITAN, n=20, dx=0.060, dz=0.044)
    radial_disc('CBOD restraining pin', a, 1.245, 0.0, 0.007, 0.002, RED, n=16, dx=0.060, dz=0.044)
    box_at('CBOD pin flag', a, 1.236, 0.0, 0.034, 0.007, 0.016, RED, bevel=0.002, segments=1, dx=0.060, dz=0.057)

    # Stencil labels on the faceplate / housing.
    text_obj('CBOD', a, 1.2428, 0.0, 0.014, WHITE, dz=-0.053)
    text_obj('REL', a, 1.2428, 0.0, 0.0105, RED, dx=-0.058, dz=0.045)
    # Small arming marks on the flywheel.
    for k in range(6):
        ang = radians(30.0 + 60.0 * k)
        radial_disc(f'CBOD flywheel tick {k + 1}', a, 1.247, 0.0, 0.0022, 0.0010, AMBER,
                    n=8, dx=0.032 * cos(ang), dz=0.032 * sin(ang))

    # Harness pigtail from CBOD down into lower housing (braided cable with connector).
    pts = [Vector(point(a, 1.242, 0.0)) + tangent(a) * 0.078 + Vector((0, 0, -0.062)),
           Vector(point(a, 1.233, 0.0)) + tangent(a) * 0.086 + Vector((0, 0, -0.118)),
           Vector(point(a, 1.196, 0.0)) + tangent(a) * 0.086 + Vector((0, 0, -0.168)),
           Vector(point(a, 1.142, 0.0)) + tangent(a) * 0.076 + Vector((0, 0, -0.176))]
    curve_pipe('CBOD harness pigtail', [tuple(p) for p in pts], 0.0045, DARK, res=1)
    radial_disc('CBOD harness connector', a, 1.134, 0.0, 0.017, 0.012, DARK, n=16, dx=0.076, dz=-0.176)


def build_catchers():
    for i, a in enumerate(CATCHER_ANGLES):
        # Foot bolted to the lower ring shoulder.
        box_at(f'Band catcher {i + 1:02d} foot', a, 1.190, -0.099, 0.040, 0.070, 0.026, DARK, bevel=0.005, segments=2)
        radial_hex(f'Band catcher {i + 1:02d} foot bolt a', a, 1.225, -0.099, 0.010, 0.006, STEEL, dx=-0.012)
        radial_hex(f'Band catcher {i + 1:02d} foot bolt b', a, 1.225, -0.099, 0.010, 0.006, STEEL, dx=0.012)
        # Riser bridging under the band.
        box_at(f'Band catcher {i + 1:02d} riser', a, 1.233, -0.094, 0.034, 0.022, 0.022, INCONEL, bevel=0.003, segments=1)
        # Spring-steel finger outside the band.
        box_at(f'Band catcher {i + 1:02d} finger', a, 1.2445, -0.012, 0.030, 0.006, 0.168, INCONEL, bevel=0.002, segments=2)
        # Top hook turned inward over the narrow tension band upper edge (band top at z=+0.050).
        box_at(f'Band catcher {i + 1:02d} hook', a, 1.229, 0.058, 0.034, 0.034, 0.012, INCONEL, bevel=0.004, segments=2)
        # Two small rivets visible on the finger.
        for dz in (-0.048, 0.018):
            radial_disc(f'Band catcher {i + 1:02d} rivet', a, 1.2475, 0.0, 0.0052, 0.0016, DARK, n=12, dz=dz)
        # Amber witness cap on the hook tip.
        axial_disc(f'Band catcher {i + 1:02d} tip', a, 1.214, 0.0645, 0.005, 0.002, AMBER, n=12)


def build_springs():
    for i, a in enumerate(SPRING_ANGLES):
        r = 0.946
        # Solid canister below the separation plane, bolted to the lower bore wall.
        cylinder_z(f'Separation spring {i + 1:02d} canister', a, r, -0.288, -0.095, 0.033, ANOD, n=28)
        axial_disc(f'Separation spring {i + 1:02d} lower cap', a, r, -0.285, 0.037, 0.012, TITAN, n=28)
        axial_disc(f'Separation spring {i + 1:02d} upper cap', a, r, -0.099, 0.037, 0.012, TITAN, n=28)
        # Axial adjustment / preload nut on top of the canister.
        hex_axial(f'Separation spring {i + 1:02d} preload nut', a, r, -0.106, 0.014, 0.012, INCONEL)
        # Lower mounting bracket to housing bore wall (r ~ 1.005).
        box_at(f'Separation spring {i + 1:02d} lower bracket', a, 0.996, -0.165, 0.058, 0.030, 0.042, TITAN, bevel=0.005, segments=2)
        # Upper reaction pad and bracket to upper ring bore wall.
        cylinder_z(f'Separation spring {i + 1:02d} push pad', a, r, 0.016, 0.046, 0.036, TITAN, n=28)
        box_at(f'Separation spring {i + 1:02d} upper bracket', a, 0.996, 0.045, 0.058, 0.030, 0.034, TITAN, bevel=0.005, segments=2)
        # Guide rod and compressed coil spring, visible through the bore.
        cylinder_z(f'Separation spring {i + 1:02d} guide rod', a, r, -0.100, 0.018, 0.0105, STEEL, n=20)
        helix(f'Separation spring {i + 1:02d} coil', a, r, -0.090, 0.014, 0.023, 0.0042, 8.0, INCONEL)


def build_umbilicals():
    for i, a in enumerate(UMBILICAL_ANGLES):
        r = 0.950
        # Mating halves on either side of the separation plane, inside the bore.
        box_at(f'Umbilical {i + 1:02d} lower shell', a, r, -0.033, 0.056, 0.040, 0.034, ANOD, bevel=0.006, segments=2)
        box_at(f'Umbilical {i + 1:02d} upper shell', a, r, 0.033, 0.056, 0.040, 0.034, ANOD, bevel=0.006, segments=2)
        box_at(f'Umbilical {i + 1:02d} lower insert', a, r, -0.0155, 0.042, 0.030, 0.004, CARBON, bevel=0.001, segments=1)
        box_at(f'Umbilical {i + 1:02d} upper insert', a, r, 0.0155, 0.042, 0.030, 0.004, CARBON, bevel=0.001, segments=1)
        # Three contact pins on the lower insert.
        for dx in (-0.012, 0.0, 0.012):
            loc = radial_pos(a, r, 0.0, dx=dx, dz=-0.009)
            lathe(f'Umbilical {i + 1:02d} pin', disc_profile(0.0024, 0.011, 0.0005), BRASS, n=10, loc=loc)
        # Brackets to the housing / ring bore wall.
        box_at(f'Umbilical {i + 1:02d} lower bracket', a, 0.995, -0.035, 0.036, 0.044, 0.026, TITAN, bevel=0.004, segments=2)
        box_at(f'Umbilical {i + 1:02d} upper bracket', a, 0.995, 0.035, 0.036, 0.044, 0.026, TITAN, bevel=0.004, segments=2)
        # Amber keying band on one side, cold-blue-less palette uses dark anodized + white stripe.
        box_at(f'Umbilical {i + 1:02d} key stripe', a, r + 0.021, -0.033, 0.010, 0.002, 0.030, AMBER, bevel=0.0, segments=1, dx=-0.018)


def build_guides():
    r = 0.953
    for i, a in enumerate(GUIDE_ANGLES):
        # Lower bracket + guide post + tapered nose.
        box_at(f'Guide pin {i + 1:02d} lower bracket', a, 0.994, -0.044, 0.046, 0.030, 0.030, TITAN, bevel=0.004, segments=2)
        cylinder_z(f'Guide pin {i + 1:02d} post', a, r, -0.082, 0.022, 0.0095, STEEL, n=20)
        lathe(f'Guide pin {i + 1:02d} nose',
              [(0.0, 0.0), (0.0095, 0.0), (0.0095, 0.006), (0.0040, 0.032), (0.0008, 0.040), (0.0, 0.040)],
              INCONEL, n=20, loc=point(a, r, 0.022), sharp=0.40)
        # Upper receiver bushing and bracket.
        lathe(f'Guide pin {i + 1:02d} receiver bushing',
              [(0.0105, 0.024), (0.018, 0.024), (0.019, 0.026), (0.019, 0.050), (0.018, 0.052), (0.0105, 0.052)],
              INCONEL, n=24, loc=point(a, r, 0.0), sharp=0.40)
        box_at(f'Guide pin {i + 1:02d} receiver arm', a, 0.975, 0.038, 0.026, 0.020, 0.018, TITAN, bevel=0.003, segments=2)
        box_at(f'Guide pin {i + 1:02d} upper bracket', a, 0.994, 0.038, 0.044, 0.030, 0.028, TITAN, bevel=0.004, segments=2)


def build_markings():
    # Nameplates placed on clear, flat regions of the adapter barrels.
    plate_radial('Upper data plate', radians(30.0), 1.135, 0.213, 0.220, 0.070,
                 'TD-25 CLAMP BAND', 0.020, ANOD, WHITE)
    plate_radial('Lower data plate', radians(330.0), 1.135, -0.213, 0.200, 0.070,
                 'MB  S/N 0007', 0.021, ANOD, WHITE)

    # Separation-plane witness arrows on both sides of the clamp, at the back (visible from rear/top).
    for a in (radians(180.0),):
        for sign in (+1, -1):
            zc = sign * 0.075
            box_at(f'Separation witness stripe {sign:+d}', a, 1.163, zc, 0.050, 0.006, 0.012, AMBER, bevel=0.0, segments=1)
            box_at(f'Separation witness chevron {sign:+d}', a, 1.164, sign * 0.060, 0.014, 0.010, 0.012, AMBER, bevel=0.0, segments=1)


def build_all():
    build_structure()
    build_clamp_band()
    build_cbod()
    build_catchers()
    build_springs()
    build_umbilicals()
    build_guides()
    build_markings()


# ----------------------------------------------------------------------------
# Build editable group, bake, export
# ----------------------------------------------------------------------------
edit = b.data.collections.new('EDIT  decoupler_m')
scene.collection.children.link(edit)
group = edit
build_all()
b.context.view_layer.update()


def squash_group_z(k):
    """Scale editable geometry about the z=0 plane in world space (radial features untouched)."""
    if abs(k - 1.0) < 1e-9:
        return
    S = Matrix.Diagonal((1.0, 1.0, k, 1.0))
    for obj in list(group.objects):
        M = obj.matrix_world.copy()
        if obj.type in {'MESH', 'CURVE'}:
            T = M.inverted() @ S @ M
            if obj.type == 'MESH':
                obj.data.transform(T)
                obj.data.update()
            else:
                for sp in obj.data.splines:
                    for p in sp.points:
                        v = T @ Vector((p.co[0], p.co[1], p.co[2]))
                        p.co = (v.x, v.y, v.z, p.co[3])
        elif obj.type == 'FONT':
            obj.location.z *= k


squash_group_z(Z_SCALE)
b.context.view_layer.update()

# Collect stats from editable objects (including modifiers / curves) through the depsgraph.
deps = b.context.evaluated_depsgraph_get()
component_count = len([o for o in edit.objects])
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
# Remove any duplicate material slots created by joining.
b.ops.object.mode_set(mode='EDIT')
b.ops.mesh.select_all(action='SELECT')
b.ops.uv.smart_project(angle_limit=radians(58.0), island_margin=0.002, scale_to_bounds=True)
b.ops.object.mode_set(mode='OBJECT')
b.context.view_layer.update()

verts = [merged.matrix_world @ v.co for v in merged.data.vertices]
min_z = min(v.z for v in verts)
max_z = max(v.z for v in verts)
max_r = max(sqrt(v.x * v.x + v.y * v.y) for v in verts)
assert abs(min_z + H / 2) < 0.0002 and abs(max_z - H / 2) < 0.0002, (min_z, max_z)
assert max_r <= W / 2 + 0.0002, max_r
merged.data.calc_loop_triangles()
tris = len(merged.data.loop_triangles)
slots = [m.name for m in merged.data.materials]
print('MERGED', PART_ID, 'components', component_count, 'verts', len(verts), 'tris', tris, 'max_r', round(max_r, 5), 'z', round(min_z, 5), round(max_z, 5), 'slots', slots, flush=True)

# Hide editable source group while rendering / saving.
edit.hide_render = True
edit.hide_viewport = True


def export_glb(path):
    b.ops.object.select_all(action='DESELECT')
    merged.select_set(True)
    b.context.view_layer.objects.active = merged
    b.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True,
                            export_yup=True, export_extras=True, export_animations=False,
                            export_tangents=True)


def export_fbx_unit(path):
    # Unit-cube FBX for catalog scale (MeshScaleM = 2.5, 2.5, 0.8).
    scale = Matrix.Diagonal((W, D, H, 1.0))
    merged.data.transform(scale.inverted())
    b.context.view_layer.update()
    b.ops.export_scene.fbx(filepath=str(path), use_selection=True, object_types={'MESH'},
                           apply_unit_scale=True, apply_scale_options='FBX_SCALE_UNITS',
                           axis_forward='-Y', axis_up='Z', mesh_smooth_type='FACE', bake_anim=False)
    merged.data.transform(scale)
    b.context.view_layer.update()


export_glb(out / (PART_ID + '.glb'))
export_fbx_unit(out / ('SM_' + PART_ID + '.fbx'))

# ----------------------------------------------------------------------------
# Mechanism metadata
# ----------------------------------------------------------------------------
components = [
    ('upper_interface_ring', 'Upper interface ring', 'Marman', 'fixed_upper'),
    ('lower_interface_ring', 'Lower interface ring', 'Marman', 'fixed_lower'),
    ('clamp_band', 'Clamp band (355 deg, gap hidden in CBOD)', 'Retention', 'open_radially_on_release'),
    ('clamp_shoes', '18 individual V-notch clamp shoes', 'Retention', 'follow_band'),
    ('cbod', 'Clamp Band Opening Device at front (-Y)', 'Release', 'flywheel_rotate'),
    ('cbod_tension_bolts', '2 redundant tangential tension bolts', 'Release', 'retract_on_release'),
    ('cbod_restraining_pin', 'Red anodized restraining pin', 'Release', 'pull_to_arm'),
    ('band_catchers', '8 spring-steel clamp band catchers', 'Capture', 'hook_retains_band'),
    ('separation_springs', '4 compressed inboard spring/pusher units', 'Separation', 'extend_plus_Z'),
    ('umbilicals', '2 inboard electrical umbilical pairs', 'Umbilical', 'disconnect_across_separation_plane'),
    ('guide_pins', '3 inboard alignment guide pins + receiver bushings', 'Guide', 'fixed_guide'),
    ('upper_housing', 'Upper adapter housing with stringers/access cover', 'Structure', 'fixed_upper'),
    ('lower_housing', 'Lower adapter housing with stringers/access cover', 'Structure', 'fixed_lower'),
    ('upper_flange', '36-bolt upper mounting flange', 'Interface', 'fixed_upper'),
    ('lower_flange', '36-bolt lower mounting flange', 'Interface', 'fixed_lower'),
]
mechanisms = {
    'schema': 'cosmfoundry.mechanisms',
    'schema_version': 1,
    'part_id': PART_ID,
    'designation': 'MB-X3-SEP-DECOUPLER-TD25-A',
    'asset_glb': PART_ID + '.glb',
    'units': 'metres',
    'axes': {'up': '+Z', 'nozzle': '-Z', 'front': '-Y'},
    'envelope_m': {'diameter': W, 'height': H},
    'separation_plane': {'z_m': 0.0, 'normal': [0.0, 0.0, 1.0], 'locked_gap_m': round(0.004 * Z_SCALE, 4)},
    'lock_state': {
        'name': 'locked',
        'clamp_shoes': 18,
        'clamp_band_deg': 355.0,
        'band_gap_center_deg': 0.0,
        'tension_bolts': 2,
        'catchers': 8,
        'separation_springs': 4,
        'spring_preload_m': round(0.028 * Z_SCALE, 4),
        'umbilical_pairs': 2,
    },
    'release_sequence': [
        {'step': 1, 'action': 'pull_restraining_pin', 'component': 'cbod_restraining_pin', 'direction': 'radial_out'},
        {'step': 2, 'action': 'release_tension_bolts', 'component': 'cbod_tension_bolts', 'travel_m': round(0.018 * Z_SCALE, 4)},
        {'step': 3, 'action': 'flywheel_rotate', 'component': 'cbod', 'axis': 'radial', 'angle_deg': 90.0},
        {'step': 4, 'action': 'clamp_band_open', 'component': 'clamp_band', 'radial_expand_m': 0.010, 'captured_by': 'band_catchers'},
        {'step': 5, 'action': 'separation_springs_extend', 'component': 'separation_springs', 'direction': '+Z', 'stroke_m': round(0.040 * Z_SCALE, 4)},
        {'step': 6, 'action': 'umbilicals_disconnect', 'component': 'umbilicals', 'separation_gap_m': round(0.020 * Z_SCALE, 4)},
    ],
    'components': [
        {'key': c[0], 'description': c[1], 'subsystem': c[2], 'motion': c[3]} for c in components
    ],
    'statistics': {'triangles': tris, 'vertices': len(verts), 'material_slots': slots,
                   'max_radius_m': round(max_r, 6), 'z_min_m': round(min_z, 6), 'z_max_m': round(max_z, 6)},
}
(out / 'mechanisms.json').write_text(json.dumps(mechanisms, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')

# ----------------------------------------------------------------------------
# Studio, renders, save
# ----------------------------------------------------------------------------
studio = b.data.collections.new('Studio')
scene.collection.children.link(studio)


def studio_obj(name, data, loc=(0, 0, 0), rot=None):
    o = b.data.objects.new(name, data)
    studio.objects.link(o)
    o.location = loc
    if rot is not None:
        o.rotation_euler = rot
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


area_light('Key softbox', (-3.8, -5.8, 5.2), 850, 4.8, (1.0, 0.90, 0.78))
area_light('Cool rim', (4.2, 2.8, 4.0), 1200, 3.8, (0.62, 0.78, 1.0))
area_light('Front fill', (1.8, -5.8, 1.3), 400, 3.6, (0.86, 0.91, 1.0))
area_light('Low kicker', (-4.5, -2.5, -1.8), 340, 3.0, (0.82, 0.88, 1.0))
area_light('Bore bounce', (0.0, -1.0, 3.8), 210, 2.4, (1.0, 0.93, 0.82))

# Dark matte studio floor for the hero render.
floor_mesh = b.data.meshes.new('Studio floor')
floor_mesh.from_pydata([(-8, -8, 0), (8, -8, 0), (8, 8, 0), (-8, 8, 0)], [], [(0, 1, 2, 3)])
floor_mat = material('Studio.Floor', (0.018, 0.023, 0.031), 0.0, 0.58)
floor_mesh.materials.append(floor_mat)
floor = studio_obj('Studio floor', floor_mesh, (0, 0, -(H / 2.0 + 0.001)))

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


pose((1.72, -3.12, 1.64), (0.0, 0.0, 0.02), 66.0, 1600, 1100)
render('decoupler_m')
pose((0.62, -2.15, 0.36), (0.0, -1.16, 0.0), 72.0, 1300, 1050)
render('decoupler_m_cbod')
pose((1.15, -0.95, 2.15), (0.0, 0.0, 0.0), 50.0, 1200, 1000)
floor.hide_render = True
render('decoupler_m_top')

# Save editable scene with the merged export copy.
b.context.preferences.filepaths.save_version = 0
b.ops.wm.save_as_mainfile(filepath=str(out / 'decoupler_m.blend'), compress=True)
print('DONE', out, flush=True)
