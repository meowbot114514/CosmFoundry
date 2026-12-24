"""Build realistic engine_forge (C2, YF-100-class single-chamber ORSC kerolox).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_engine_forge_real.py -- Art/CF25R/engine_forge

Envelope: 2.5 m diameter x 3.2 m high, origin at centre, +Z up, nozzle exit at z=-1.6.
Design archetype: C2 complex staged-combustion (oxygen-rich staged combustion).
This is an original engineering reconstruction, not a YF-100/RD-180 replica.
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
PART_ID = 'engine_forge'
W, D, H = 2.5, 2.5, 3.2
TOP_Z = H / 2.0
BOT_Z = -H / 2.0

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
scene.world = b.data.worlds.new('Engine Studio World')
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


AL = material('MB.AlLithium2195', (0.405, 0.435, 0.415), 0.85, 0.38)
ANOD = material('MB.AlAnodized7075', (0.115, 0.140, 0.175), 0.62, 0.42)
STEEL = material('MB.Steel17-7', (0.58, 0.60, 0.63), 0.92, 0.25)
INCONEL = material('MB.Inconel718', (0.300, 0.250, 0.190), 0.84, 0.37)
HEAT = material('MB.HeatTintedInconel', (0.160, 0.105, 0.065), 0.82, 0.44)
TITAN = material('MB.Titanium6Al4V', (0.32, 0.34, 0.37), 0.82, 0.40)
DARK = material('MB.Gunmetal', (0.036, 0.042, 0.052), 0.72, 0.33)
COPPER = material('MB.CopperAlloy', (0.42, 0.205, 0.080), 0.88, 0.34)
GOLD = material('MB.GoldMLI', (0.46, 0.275, 0.060), 0.84, 0.35)
CARBON = material('MB.CarbonCarbon', (0.020, 0.020, 0.023), 0.22, 0.62)
AMBER = material('MB.AmberAnodized', (0.78, 0.34, 0.025), 0.46, 0.28)
RED = material('MB.SafetyRed', (0.58, 0.035, 0.022), 0.38, 0.30)
WHITE = material('MB.MarkingWhite', (0.82, 0.80, 0.72), 0.08, 0.52)
BRASS = material('MB.Brass', (0.62, 0.44, 0.16), 0.86, 0.30)

# ----------------------------------------------------------------------------
# Helpers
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


def disc_profile(rad, depth, chamfer=0.0025):
    c = min(chamfer, depth * 0.25, rad * 0.2)
    return [(0.0, -depth / 2), (rad - c, -depth / 2), (rad, -depth / 2 + c),
            (rad, depth / 2 - c), (rad - c, depth / 2), (0.0, depth / 2)]


def axial_disc(name, a, r, z, rad, depth, mat, n=20):
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=point(a, r, z))


def hex_axial(name, a, r, z, rad, depth, mat):
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=point(a, r, z), smooth=False)


def axial_bolt(name, a, r, z_base, sign=1, rad=0.024, h=0.014, mat=STEEL, washer=True):
    if washer:
        axial_disc(name + ' washer', a, r, z_base + sign * 0.002, rad * 1.22, 0.004, DARK, n=20)
    hex_axial(name, a, r, z_base + sign * (0.004 + h / 2), rad, h, mat)


def rod(name, p1, p2, rad, mat, n=20, chamfer=0.003):
    p1 = Vector(p1)
    p2 = Vector(p2)
    d = p2 - p1
    length = d.length
    if length < 1e-6:
        return None
    mid = (p1 + p2) * 0.5
    c = min(chamfer, length * 0.2, rad * 0.2)
    o = lathe(name, disc_profile(rad, length, c), mat, n=n, loc=mid)
    o.rotation_euler = d.to_track_quat('Z', 'Y').to_euler()
    return o


def sphere(name, center, rad, mat, n=28, zscale=1.0, nlat=10):
    prof = [(0.0, -rad)]
    for i in range(1, nlat):
        t = pi * i / nlat
        prof.append((rad * sin(t), -rad * cos(t)))
    prof.append((0.0, rad))
    o = lathe(name, prof, mat, n=n, loc=center)
    if zscale != 1.0:
        o.scale = (1.0, 1.0, zscale)
    return o


def torus_axis(name, R0, rx, rz, mat, n_major=64, n_minor=18, loc=(0, 0, 0), rot=None, sharp=0.40):
    """Torus/scroll centred on the local Z axis: major radius R0, radial tube rx, axial tube rz."""
    prof = [(R0 + rx * cos(t), rz * sin(t)) for t in angles(n_minor)]
    return lathe(name, prof, mat, n=n_major, loc=loc, rot=rot, sharp=sharp)


def hex_ring(name, a, r, z, rad, depth, count, mat, phase=0.0, axis_radial=False):
    objs = []
    for i, ang in enumerate(angles(count, phase)):
        if axis_radial:
            # hex disc around a radial bolt at global azimuth a + ang
            az = a + ang
            prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
            loc = Vector(point(az, r + depth / 2, z))
            o = lathe(f'{name} {i + 1:02d}', prof, mat, n=6, loc=loc, rot=(pi / 2, 0, az), smooth=False)
        else:
            o = hex_axial(f'{name} {i + 1:02d}', ang, r, z, rad, depth, mat)
        objs.append(o)
    return objs


def catmull(points, samples=10):
    pts = [Vector(p) for p in points]
    if len(pts) < 2:
        return pts
    ext = [pts[0] + (pts[0] - pts[1])] + pts + [pts[-1] + (pts[-1] - pts[-2])]
    out_pts = []
    for i in range(len(pts) - 1):
        p0, p1, p2, p3 = ext[i], ext[i + 1], ext[i + 2], ext[i + 3]
        for s in range(samples):
            t = s / samples
            t2 = t * t
            t3 = t2 * t
            out_pts.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2
                                  + (-p0 + 3 * p1 - 3 * p2 + p3) * t3))
    out_pts.append(pts[-1])
    return out_pts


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


def pipe_smooth(name, waypoints, radius, mat, res=2, samples=10):
    return pipe(name, catmull(waypoints, samples), radius, mat, res=res)


def clamp_on_curve(name, waypoints, frac, radius, length, mat, samples=10, n=24):
    pts = catmull(waypoints, samples)
    idx = max(1, min(len(pts) - 2, int(round(frac * (len(pts) - 1)))))
    d = (pts[idx + 1] - pts[idx - 1]).normalized()
    return pipe_collar(name, pts[idx], d, radius, length, mat, n=n)


def pipe_collar(name, p, direction, radius, length, mat, n=20):
    p = Vector(p)
    d = Vector(direction).normalized()
    return rod(name, p - d * length / 2, p + d * length / 2, radius, mat, n=n, chamfer=0.002)


def radial_disc(name, a, r_face, z, rad, depth, mat, n=20, dx=0.0, dz=0.0):
    c = Vector(point(a, r_face + depth / 2, z)) + tangent(a) * dx + Vector((0, 0, dz))
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=c, rot=(pi / 2, 0, a))


def radial_hex(name, a, r_face, z, rad, depth, mat, dx=0.0, dz=0.0):
    c = Vector(point(a, r_face + depth / 2, z)) + tangent(a) * dx + Vector((0, 0, dz))
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=c, rot=(pi / 2, 0, a), smooth=False)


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
    loc = Vector(point(a, r, z)) + tangent(a) * dx + Vector((0, 0, dz))
    o.location = loc
    o.rotation_euler = (pi / 2, 0, a)
    data.materials.append(mat)
    return o


# ----------------------------------------------------------------------------
# Layout constants
# ----------------------------------------------------------------------------
PUMP_AZ = radians(120.0)
PUMP_R = 0.66
ACT_AZ = [radians(315.0), radians(45.0)]
STRUT_AZ = [radians(0.0), radians(90.0), radians(180.0), radians(270.0)]

# ----------------------------------------------------------------------------
# Nozzle / chamber
# ----------------------------------------------------------------------------
def smooth2d(points, subdiv=4):
    """Dense Catmull-Rom resampling of a 2D polyline (used for the bell nozzle contour)."""
    pts = [Vector((p[0], p[1])) for p in points]
    ext = [pts[0] + (pts[0] - pts[1])] + pts + [pts[-1] + (pts[-1] - pts[-2])]
    out_pts = []
    for i in range(len(pts) - 1):
        p0, p1, p2, p3 = ext[i], ext[i + 1], ext[i + 2], ext[i + 3]
        for s in range(subdiv):
            t = s / subdiv
            t2 = t * t
            t3 = t2 * t
            q = 0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2
                       + (-p0 + 3 * p1 - 3 * p2 + p3) * t3)
            out_pts.append((max(0.0, q.x), q.y))
    out_pts.append((pts[-1].x, pts[-1].y))
    return out_pts


def nozzle_wall_r(z):
    for (r0, z0), (r1, z1) in zip(NOZZLE_OUTER_BASE, NOZZLE_OUTER_BASE[1:]):
        if z1 <= z <= z0:
            t = (z - z0) / (z1 - z0)
            return r0 + (r1 - r0) * t
    return NOZZLE_OUTER_BASE[0][0] if z > NOZZLE_OUTER_BASE[0][1] else NOZZLE_OUTER_BASE[-1][0]


NOZZLE_OUTER_BASE = [
    (0.302, 0.560), (0.300, 0.430), (0.296, 0.300), (0.292, 0.160), (0.270, 0.020),
    (0.225, -0.110), (0.190, -0.220), (0.205, -0.300), (0.265, -0.420), (0.355, -0.560),
    (0.470, -0.760), (0.585, -0.980), (0.700, -1.190), (0.790, -1.350), (0.850, -1.500),
    (0.872, -1.575),
]
NOZZLE_OUTER = smooth2d(NOZZLE_OUTER_BASE, 2)
WALL = 0.032
NOZZLE_INNER = [(max(0.02, r - WALL), z) for r, z in reversed(NOZZLE_OUTER)]
NOZZLE_PROFILE = NOZZLE_OUTER + NOZZLE_INNER
LINER_START = next(i for i, (_, z) in enumerate(NOZZLE_OUTER) if z <= -0.215)


def build_nozzle():
    noz = lathe('Chamber and nozzle jacket', NOZZLE_PROFILE, INCONEL, n=96, sharp=0.55)
    # Heat-tinted lower nozzle extension (assign a second material slot by face height).
    noz.data.materials.append(HEAT)
    for poly in noz.data.polygons:
        zc = sum(noz.data.vertices[i].co.z for i in poly.vertices) / len(poly.vertices)
        if zc < -0.62:
            poly.material_index = 1

    # Exit lip / stiffening ring, defines the bottom of the envelope at z=-1.600.
    lip = [
        (0.850, -1.600), (0.884, -1.600), (0.892, -1.588), (0.888, -1.552),
        (0.864, -1.542), (0.846, -1.552), (0.840, -1.584),
    ]
    lathe('Nozzle exit lip', lip, INCONEL, n=128, sharp=0.38)

    # Interior carbon-carbon liner (thin nested shell just inside the jacket wall, visible from below).
    liner_outer = [(r - WALL - 0.006, z) for r, z in NOZZLE_OUTER[LINER_START:]]
    liner_inner = [(max(0.02, r - WALL - 0.012), z) for r, z in reversed(NOZZLE_OUTER[LINER_START:])]
    lathe('Nozzle inner liner', liner_outer + liner_inner, CARBON, n=64, sharp=0.60)

    # Circumferential stiffening hoops / coolant manifolds.
    def hoop(name, zc, r_wall, h, thick, mat, chamfer=0.006):
        prof = [
            (r_wall - 0.010, zc - h / 2), (r_wall + thick, zc - h / 2 + chamfer),
            (r_wall + thick, zc + h / 2 - chamfer), (r_wall - 0.010, zc + h / 2),
        ]
        return lathe(name, prof, mat, n=96, sharp=0.38)

    hoops = [
        ('Regen inlet manifold', -0.120, 0.064, 0.038, COPPER, 0.010),
        ('Nozzle throat hoop', -0.235, 0.048, 0.028, STEEL, 0.007),
        ('Regen outlet manifold', 0.452, 0.072, 0.036, COPPER, 0.010),
        ('Chamber stiffener A', 0.235, 0.038, 0.022, STEEL, 0.006),
        ('Nozzle stiffener A', -0.460, 0.040, 0.024, INCONEL, 0.006),
        ('Nozzle stiffener B', -0.800, 0.042, 0.024, HEAT, 0.007),
        ('Nozzle stiffener C', -1.150, 0.042, 0.024, HEAT, 0.007),
        ('Nozzle stiffener D', -1.430, 0.038, 0.022, INCONEL, 0.006),
    ]
    for name, zc, h, thick, mat, chamfer in hoops:
        hoop(name, zc, nozzle_wall_r(zc), h, thick, mat, chamfer=chamfer)

    # Clamp lugs on selected hoops (riveted brackets).
    for zidx, (zc, thick) in enumerate([(-0.120, 0.038), (-0.460, 0.024), (-0.800, 0.024), (-1.150, 0.024)]):
        r_lug = nozzle_wall_r(zc) + thick
        for j, a in enumerate((radians(150.0), radians(330.0))):
            o = mesh_obj('Nozzle hoop clamp %d %d' % (zidx, j + 1), [(-0.030, -0.012, -0.024), (0.030, -0.012, -0.024),
                                                                    (0.030, 0.010, -0.024), (-0.030, 0.010, -0.024),
                                                                    (-0.030, -0.012, 0.024), (0.030, -0.012, 0.024),
                                                                    (0.030, 0.010, 0.024), (-0.030, 0.010, 0.024)],
                           [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i) for i in range(4)],
                           TITAN, smooth=False)
            o.location = point(a, r_lug + 0.006, zc)
            o.rotation_euler = (0, 0, a)
            md = o.modifiers.new('Machined edges', 'BEVEL')
            md.width = 0.006
            md.segments = 2
            for dz in (-0.014, 0.014):
                radial_hex('Nozzle hoop clamp bolt', a, r_lug + 0.016, zc, 0.008, 0.005, DARK, dx=0.0, dz=dz)


def build_injector_and_dome():
    # Main injector head / oxidizer dome: sits on top of the chamber at z = 0.56.
    prof = [
        (0.0, 0.560), (0.355, 0.560), (0.382, 0.580), (0.392, 0.612), (0.386, 0.650),
        (0.352, 0.690), (0.300, 0.745), (0.250, 0.795), (0.215, 0.835), (0.205, 0.870),
        (0.0, 0.870),
    ]
    lathe('Injector head and oxidizer dome', prof, INCONEL, n=96, sharp=0.45)

    # Injector flange with 24 bolts.
    lathe('Injector flange ring',
          [(0.300, 0.542), (0.408, 0.542), (0.420, 0.555), (0.420, 0.592), (0.402, 0.606), (0.300, 0.606)],
          STEEL, n=96, sharp=0.35)
    for i, a in enumerate(angles(24, radians(7.5))):
        radial_hex(f'Injector flange bolt {i + 1:02d}', a, 0.420, 0.574, 0.014, 0.010, DARK)

    # Igniter and wiring.
    igniter_boss0 = cyl(305, 0.315, 0.690)
    igniter_boss1 = cyl(305, 0.365, 0.715)
    rod('Igniter boss', igniter_boss0, igniter_boss1, 0.040, BRASS, n=20)
    rod('Igniter cap', igniter_boss1, igniter_boss1 + (igniter_boss1 - igniter_boss0).normalized() * 0.028, 0.029, ANOD, n=20)
    # Two pressure instrumentation bosses rooted inside the injector dome surface.
    for label, az, zc, r0, rad in (('Chamber pressure port', 225.0, 0.735, 0.300, 0.022),
                                   ('Fuel inlet pressure port', 250.0, 0.770, 0.260, 0.018)):
        p0 = cyl(az, r0, zc)
        p1 = cyl(az, r0 + 0.058, zc + 0.025)
        rod(label + ' boss', p0, p1, rad, STEEL, n=20)
        rod(label + ' cap', p1, p1 + (p1 - p0).normalized() * 0.018, rad * 0.72, ANOD, n=6)
    # Engine-side plug on the gimbal thrust-cone flange.
    rod('Igniter harness plug', cyl(330, 0.256, 0.878), cyl(330, 0.282, 0.878), 0.020, DARK, n=18)
    pipe_smooth('Igniter cable',
                [igniter_boss1 + (igniter_boss1 - igniter_boss0).normalized() * 0.018, cyl(312, 0.42, 0.77),
                 cyl(322, 0.40, 0.85), cyl(330, 0.31, 0.90), cyl(330, 0.282, 0.878)],
                0.013, DARK, res=1, samples=8)

    # Purge / sense lines around the injector.
    pipe_smooth('Injector purge line A', [cyl(10, 0.38, 0.60), cyl(20, 0.46, 0.67), cyl(35, 0.49, 0.76), cyl(48, 0.33, 0.70)],
                0.014, STEEL, res=1, samples=9)
    pipe_smooth('Injector purge line B', [cyl(200, 0.37, 0.62), cyl(210, 0.48, 0.70), cyl(230, 0.44, 0.80), cyl(238, 0.26, 0.77)],
                0.012, BRASS, res=1, samples=9)


# ----------------------------------------------------------------------------
# Thrust structure, gimbal and TVC actuators
# ----------------------------------------------------------------------------
def build_thrust_structure():
    # Top mounting ring (vehicle interface).
    ring = [
        (0.980, 1.494), (1.226, 1.494), (1.242, 1.508), (1.242, 1.566),
        (1.226, 1.582), (1.018, 1.582), (1.000, 1.570), (0.980, 1.558),
    ]
    lathe('Engine mounting ring', ring, AL, n=128, sharp=0.38)
    for i, a in enumerate(angles(36, radians(5.0))):
        axial_bolt(f'Engine mounting ring bolt {i + 1:02d}', a, 1.108, 1.582, sign=+1, rad=0.024, h=0.014, mat=STEEL)

    # Four tubular thrust struts from the outer ring to the gimbal housing.
    for i, a in enumerate(STRUT_AZ):
        p_ring = cyl(math.degrees(a), 1.004, 1.486)
        p_hub = cyl(math.degrees(a), 0.257, 1.300)
        rod(f'Thrust strut {i + 1:02d}', p_ring, p_hub, 0.056, TITAN, n=24)
        d = (p_hub - p_ring).normalized()
        # End collars and clevis blocks.
        pipe_collar(f'Thrust strut {i + 1:02d} outer collar', p_ring + d * 0.105, d, 0.072, 0.085, STEEL, n=24)
        pipe_collar(f'Thrust strut {i + 1:02d} inner collar', p_hub - d * 0.070, d, 0.070, 0.075, STEEL, n=24)
        # Outer bracket under the mounting ring.
        c = cyl(math.degrees(a), 1.004, 1.462)
        rod(f'Thrust strut {i + 1:02d} outer bracket', cyl(math.degrees(a), 1.010, 1.500), c, 0.075, ANOD, n=6)
        # Inner gusset at the gimbal block.
        rod(f'Thrust strut {i + 1:02d} inner bracket', cyl(math.degrees(a), 0.255, 1.320), cyl(math.degrees(a), 0.335, 1.285), 0.070, ANOD, n=6)

    # Gimbal upper block (vehicle side).
    lathe('Gimbal upper housing',
          [(0.0, 1.262), (0.205, 1.262), (0.242, 1.282), (0.252, 1.310), (0.252, 1.360), (0.232, 1.386),
           (0.186, 1.404), (0.138, 1.412), (0.0, 1.412)], ANOD, n=64, sharp=0.42)
    lathe('Gimbal upper flange', [(0.135, 1.400), (0.230, 1.400), (0.246, 1.386), (0.246, 1.376), (0.135, 1.376)],
          STEEL, n=64, sharp=0.35)
    for i, a in enumerate(angles(12, radians(15.0))):
        axial_disc(f'Gimbal upper flange bolt {i + 1:02d}', a, 0.192, 1.400, 0.020, 0.012, DARK, n=6)

    # Gimbal bearing ball and orthogonal trunnion pins.
    sphere('Gimbal bearing ball', (0.0, 0.0, 1.205), 0.132, STEEL, n=40, zscale=1.0)
    lathe('Gimbal bearing cage', [(0.0, 1.205 - 0.092), (0.095, 1.205 - 0.092), (0.112, 1.205 - 0.072),
                                  (0.112, 1.205 + 0.072), (0.095, 1.205 + 0.092), (0.0, 1.205 + 0.092)],
          DARK, n=40, sharp=0.40)
    for axis, label in ((Vector((1, 0, 0)), 'X'), (Vector((0, 1, 0)), 'Y')):
        p1 = Vector((0, 0, 1.205)) - axis * 0.245
        p2 = Vector((0, 0, 1.205)) + axis * 0.245
        rod(f'Gimbal trunnion {label}', p1, p2, 0.040, INCONEL, n=24)
        for sgn, p in ((-1, p1), (1, p2)):
            pipe_collar(f'Gimbal trunnion {label} cap {sgn:+d}', p + axis * sgn * 0.018, axis, 0.060, 0.034, TITAN, n=6)
            # bearing block around pin
            bp = Vector((0, 0, 1.205)) + axis * sgn * 0.185
            box_center = bp + Vector((0, 0, 0.0))
            rod(f'Gimbal trunnion {label} bearing {sgn:+d}', box_center - axis * sgn * 0.025, box_center + axis * sgn * 0.025,
                0.068, ANOD, n=28)

    # Gimbal lower yoke and thrust cone to the injector dome.
    lathe('Gimbal lower yoke',
          [(0.0, 1.070), (0.150, 1.070), (0.195, 1.090), (0.205, 1.120), (0.195, 1.145), (0.142, 1.155),
           (0.0, 1.155)], TITAN, n=56, sharp=0.42)
    lathe('Gimbal thrust cone',
          [(0.0, 0.845), (0.190, 0.845), (0.230, 0.870), (0.238, 0.900), (0.210, 1.035), (0.166, 1.070),
           (0.0, 1.070)], AL, n=64, sharp=0.42)
    lathe('Thrust cone lower flange', [(0.185, 0.850), (0.252, 0.850), (0.258, 0.862), (0.258, 0.892),
                                       (0.245, 0.905), (0.185, 0.905)], STEEL, n=64, sharp=0.35)
    lathe('Thrust cone upper flange', [(0.160, 1.055), (0.216, 1.055), (0.226, 1.066), (0.226, 1.084),
                                       (0.160, 1.084)], STEEL, n=64, sharp=0.35)
    for i, a in enumerate(angles(16, radians(11.25))):
        radial_hex(f'Thrust cone base bolt {i + 1:02d}', a, 0.258, 0.878, 0.013, 0.008, DARK)
        axial_disc(f'Thrust cone top bolt {i + 1:02d}', a, 0.193, 1.084, 0.012, 0.008, DARK, n=12)
    # Small gussets between cone and lower flange.
    for i, a in enumerate(angles(8, radians(22.5))):
        box_at = None
        # use simple radial triangular braces as small boxes
        o = mesh_obj(f'Thrust cone gusset {i + 1:02d}',
                     [(-0.018, 0.0, 0.0), (0.018, 0.0, 0.0), (-0.018, 0.0, -0.12), (0.012, -0.045, -0.12),
                      (-0.018, 0.014, 0.0), (0.018, 0.014, 0.0), (-0.018, 0.014, -0.12), (0.012, -0.015, -0.12)],
                     [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i0, (i0 + 1) % 4, 4 + (i0 + 1) % 4, 4 + i0) for i0 in range(4)],
                     TITAN, smooth=False)
        o.location = point(a, 0.228, 0.905)
        o.rotation_euler = (0, 0, a)


def build_actuators():
    for i, a in enumerate(ACT_AZ):
        az = math.degrees(a)
        p_up = cyl(az, 0.925, 1.372)
        p_low = cyl(az, 0.525, 0.028)
        d = (p_low - p_up).normalized()
        length = (p_low - p_up).length
        # Actuator upper cylinder body (dark anodized) and rod (chrome).
        p_body_bot = p_up + d * 0.035
        p_body_end = p_up + d * (length * 0.58)
        rod(f'TVC actuator {i + 1} body', p_body_bot, p_body_end, 0.060, ANOD, n=28)
        pipe_collar(f'TVC actuator {i + 1} top gland', p_body_bot + d * 0.025, d, 0.070, 0.060, STEEL, n=28)
        pipe_collar(f'TVC actuator {i + 1} rod gland', p_body_end, d, 0.069, 0.052, STEEL, n=28)
        rod(f'TVC actuator {i + 1} rod', p_body_end - d * 0.010, p_low, 0.031, STEEL, n=24)
        # Servo valve block on the cylinder.
        valve_pos = p_up + d * 0.19 + tangent(a) * 0.065
        box = mesh_obj(f'TVC actuator {i + 1} servo block',
                       [(-0.045, -0.035, -0.060), (0.045, -0.035, -0.060), (0.045, 0.035, -0.060), (-0.045, 0.035, -0.060),
                        (-0.045, -0.035, 0.060), (0.045, -0.035, 0.060), (0.045, 0.035, 0.060), (-0.045, 0.035, 0.060)],
                       [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i0, (i0 + 1) % 4, 4 + (i0 + 1) % 4, 4 + i0) for i0 in range(4)],
                       STEEL)
        box.location = valve_pos
        box.rotation_euler = (0, 0, a)
        md = box.modifiers.new('Machined edges', 'BEVEL')
        md.width = 0.008
        md.segments = 2
        # Hydraulic jumper hoses from servo block to cylinder end.
        hose_pts = [valve_pos + tangent(a) * 0.03 + Vector((0, 0, 0.05)),
                    valve_pos + tangent(a) * 0.07 + Vector((0, 0, 0.14)),
                    p_up + d * 0.09 + tangent(a) * 0.065,
                    p_up + d * 0.07 + tangent(a) * 0.020]
        pipe_smooth(f'TVC actuator {i + 1} hydraulic hose A', hose_pts, 0.014, DARK, res=1, samples=8)
        # Upper clevis bracket from mounting ring underside.
        p_ring = cyl(az, 1.010, 1.494)
        rod(f'TVC actuator {i + 1} upper bracket', p_ring, p_up, 0.042, TITAN, n=8)
        # Pin through clevis.
        pin_dir = tangent(a)
        rod(f'TVC actuator {i + 1} upper pin', p_up - pin_dir * 0.070, p_up + pin_dir * 0.070, 0.024, STEEL, n=20)
        for s in (-1, 1):
            pipe_collar(f'TVC actuator {i + 1} upper cap {s:+d}', p_up + pin_dir * s * 0.065, pin_dir, 0.032, 0.018, ANOD, n=16)
        # Lower clevis bracket rooted in a real mounting pad on the chamber wall at z=0.028.
        wall_z = 0.028
        p_wall = cyl(az, nozzle_wall_r(wall_z) - 0.012, wall_z)
        rod(f'TVC actuator {i + 1} lower pad', cyl(az, nozzle_wall_r(wall_z) - 0.020, wall_z), cyl(az, nozzle_wall_r(wall_z) + 0.025, wall_z),
            0.072, ANOD, n=12)
        rod(f'TVC actuator {i + 1} lower bracket', p_wall, p_low, 0.044, TITAN, n=8)
        rod(f'TVC actuator {i + 1} lower pin', p_low - pin_dir * 0.068, p_low + pin_dir * 0.068, 0.024, STEEL, n=20)
        for s in (-1, 1):
            pipe_collar(f'TVC actuator {i + 1} lower cap {s:+d}', p_low + pin_dir * s * 0.063, pin_dir, 0.032, 0.018, ANOD, n=16)
        # Hard hydraulic line clipped to the body.
        pipe_smooth(f'TVC actuator {i + 1} hydraulic feed',
                    [p_up + d * 0.10 + tangent(a) * 0.075, p_up + d * 0.23 + tangent(a) * 0.085,
                     p_up + d * 0.46 + tangent(a) * 0.080, p_body_end + tangent(a) * 0.072],
                    0.011, STEEL, res=1, samples=7)


# ----------------------------------------------------------------------------
# Turbopump, preburner, valves, ducts, heat exchanger
# ----------------------------------------------------------------------------
def build_turbopump():
    px, py = point(PUMP_AZ, PUMP_R, 0.0)[:2]

    def at_axis(z):
        return (px, py, z)

    # LOX pump volute (lower), turbine housing (middle), fuel pump volute (upper).
    torus_axis('LOX pump volute', 0.158, 0.064, 0.058, STEEL, n_major=44, n_minor=14, loc=at_axis(0.300), sharp=0.36)
    torus_axis('Fuel pump volute', 0.144, 0.056, 0.051, TITAN, n_major=44, n_minor=14, loc=at_axis(0.770), sharp=0.36)
    torus_axis('Turbine scroll', 0.132, 0.050, 0.048, HEAT, n_major=40, n_minor=12, loc=at_axis(0.530), sharp=0.38)
    # Central shaft / bearing housings.
    lathe('Turbopump shaft lower housing', disc_profile(0.098, 0.300, 0.008), ANOD, n=40, loc=at_axis(0.310), sharp=0.42)
    lathe('Turbopump shaft upper housing', disc_profile(0.086, 0.330, 0.008), ANOD, n=40, loc=at_axis(0.670), sharp=0.42)
    lathe('Turbopump bearing cartridge lower', disc_profile(0.118, 0.075, 0.006), STEEL, n=40, loc=at_axis(0.405), sharp=0.40)
    lathe('Turbopump bearing cartridge upper', disc_profile(0.104, 0.068, 0.006), STEEL, n=40, loc=at_axis(0.628), sharp=0.40)
    lathe('Turbopump top cap', disc_profile(0.105, 0.055, 0.008), DARK, n=40, loc=at_axis(0.842), sharp=0.38)
    lathe('Turbopump bottom closure', disc_profile(0.115, 0.045, 0.008), DARK, n=40, loc=at_axis(0.208), sharp=0.38)

    # Volute flange bolts (visual detail around the LOX pump).
    for i, ang in enumerate(angles(16)):
        bx = px + 0.222 * cos(ang)
        by = py + 0.222 * sin(ang)
        lathe(f'LOX pump cover bolt {i + 1:02d}', disc_profile(0.011, 0.075, 0.002), DARK, n=12, loc=(bx, by, 0.300))

    # Pump mounting saddle and two struts to the chamber.
    box = mesh_obj('Turbopump mounting saddle',
                   [(-0.095, -0.185, -0.035), (0.095, -0.185, -0.035), (0.095, 0.185, -0.035), (-0.095, 0.185, -0.035),
                    (-0.085, -0.180, 0.035), (0.085, -0.180, 0.035), (0.085, 0.180, 0.035), (-0.085, 0.180, 0.035)],
                   [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i0, (i0 + 1) % 4, 4 + (i0 + 1) % 4, 4 + i0) for i0 in range(4)],
                   ANOD)
    md = box.modifiers.new('Machined edges', 'BEVEL')
    md.width = 0.012
    md.segments = 2
    # A transverse saddle beam that bridges the chamber wall (r~0.30) and the pump shaft housing (r~0.65).
    box.location = point(PUMP_AZ, 0.470, 0.385)
    box.rotation_euler = (0, 0, PUMP_AZ)
    for i0, dx in enumerate((-0.055, 0.055)):
        loc_b = Vector(point(PUMP_AZ, 0.612, 0.426)) + tangent(PUMP_AZ) * dx
        lathe(f'Turbopump saddle bolt {i0 + 1}', disc_profile(0.020, 0.012, 0.002), STEEL, n=6, loc=loc_b, smooth=False)
    for k, (z0, r0) in enumerate(((0.30, 0.81), (0.52, 0.79))):
        rod(f'Turbopump support strut {k + 1}', point(PUMP_AZ, PUMP_R - 0.085, z0 + 0.03), cyl(120.0, 0.295, z0 + 0.03 + (0.05 if k == 0 else -0.02)),
            0.040, TITAN, n=8)
        # chamber-side lug
        cyl_base = point(PUMP_AZ, 0.318, z0 + 0.03 + (0.05 if k == 0 else -0.02))
        lathe(f'Turbopump support lug {k + 1}', disc_profile(0.055, 0.085, 0.006), ANOD, n=8, loc=cyl_base, sharp=0.40)

    # Fuel pump top axial inlet with flange (vehicle feed interface).
    lathe('Fuel inlet duct', disc_profile(0.062, 0.185, 0.006), STEEL, n=32, loc=at_axis(0.958), sharp=0.40)
    lathe('Fuel inlet flange', [(0.0, 0.0), (0.104, 0.0), (0.112, 0.008), (0.112, 0.028), (0.100, 0.042), (0.0, 0.042)],
          ANOD, n=32, loc=at_axis(1.030), sharp=0.36)
    for i, ang in enumerate(angles(8, pi / 8)):
        hx = px + 0.083 * cos(ang)
        hy = py + 0.083 * sin(ang)
        lathe(f'Fuel inlet flange bolt {i + 1}', disc_profile(0.017, 0.014, 0.002), STEEL, n=6, loc=(hx, hy, 1.076), smooth=False)
    # Bellows rings on fuel inlet.
    for k, zc in enumerate((0.905, 0.940, 0.975, 1.010)):
        torus_axis(f'Fuel inlet bellows {k + 1}', 0.062, 0.012, 0.008, INCONEL, n_major=24, n_minor=8, loc=at_axis(zc))
    lathe('Fuel inlet elbow flange', disc_profile(0.082, 0.040, 0.006), ANOD, n=32, loc=at_axis(0.848), sharp=0.40)

    # LOX inlet: proper axial inlet into the bottom of the LOX pump, U-bend below the pump, then up to the feed flange.
    feed_floor = Vector((0.930 * sin(radians(151.0)), -0.930 * cos(radians(151.0)), 0.0))
    dir_to_feed = (feed_floor - Vector((px, py, 0.0))).normalized()
    lox_pts = [Vector((px, py, 0.165)), Vector((px, py, 0.080)),
               Vector((px, py, 0.018)) + dir_to_feed * 0.105,
               Vector((px, py, 0.010)) + dir_to_feed * 0.300,
               cyl(150.0, 0.920, 0.130), cyl(150.0, 0.952, 0.420), cyl(151.0, 0.960, 0.700),
               cyl(151.0, 0.960, 0.920), cyl(151.0, 0.960, 1.035)]
    pipe_smooth('LOX inlet elbow', lox_pts, 0.076, STEEL, res=3, samples=10)
    lathe('LOX pump inlet flange',
          [(0.074, 0.150), (0.120, 0.150), (0.128, 0.159), (0.128, 0.190), (0.116, 0.203), (0.074, 0.203)],
          ANOD, n=36, loc=at_axis(0.0), sharp=0.35)
    pipe_collar('LOX inlet flange', cyl(151.0, 0.960, 1.035), Vector((0, 0, 1)), 0.112, 0.040, ANOD, n=32)
    lox_top = cyl(151.0, 0.960, 1.055)
    for i, ang in enumerate(angles(8, pi / 8)):
        lathe(f'LOX inlet flange bolt {i + 1}', disc_profile(0.018, 0.014, 0.002), n=6,
              loc=(lox_top.x + 0.082 * cos(ang), lox_top.y + 0.082 * sin(ang), 1.055 + 0.007), mat=STEEL, smooth=False)
    for k, zc in enumerate((0.505, 0.535, 0.565, 0.595)):
        pipe_collar(f'LOX inlet bellows {k + 1}', cyl(150.4, 0.958, zc), Vector((0, 0, 1)), 0.086, 0.016, INCONEL, n=28)

    # (The former floating sense line was removed; only lines with real endpoints are kept.)


def build_preburner_and_hot_gas():
    # Oxidizer-rich preburner: vertical capsule beside the chamber.
    pb_a = 75.0
    pb_r = 0.555
    pb_z0, pb_z1 = 0.335, 0.650
    lathe('Preburner body', disc_profile(0.125, pb_z1 - pb_z0, 0.040), INCONEL, n=40, loc=cyl(pb_a, pb_r, (pb_z0 + pb_z1) / 2), sharp=0.50)
    # Hot-gas heat tint on the upper half via second material slot.
    pb = b.data.objects.get('Preburner body')
    pb.data.materials.append(HEAT)
    for poly in pb.data.polygons:
        if poly.center.z > 0.05:
            poly.material_index = 1
    # Flanges and clamp band (bolts are placed around the preburner's own local axis, not the engine axis).
    pb_px, pb_py = point(radians(pb_a), pb_r, 0.0)[:2]
    for k, zc in enumerate((0.372, 0.612)):
        lathe(f'Preburner clamp flange {k + 1}', [(0.125, zc - 0.016), (0.155, zc - 0.016), (0.160, zc - 0.008),
                                                  (0.160, zc + 0.008), (0.155, zc + 0.016), (0.125, zc + 0.016)],
              STEEL, n=40, loc=cyl(pb_a, pb_r, 0.0), sharp=0.35)
        for i, ang in enumerate(angles(12, radians(15))):
            bx = pb_px + 0.142 * cos(ang)
            by = pb_py + 0.142 * sin(ang)
            lathe(f'Preburner flange bolt {k + 1} {i + 1:02d}', disc_profile(0.011, 0.016, 0.002), STEEL, n=6,
                  loc=(bx, by, zc + 0.023), smooth=False)
    # Preburner injector dome on top and igniter.
    sphere('Preburner upper dome', cyl(pb_a, pb_r, 0.650), 0.120, HEAT, n=36, zscale=0.55, nlat=8)
    sphere('Preburner lower dome', cyl(pb_a, pb_r, 0.340), 0.105, INCONEL, n=36, zscale=0.50, nlat=8)
    rod('Preburner igniter', cyl(pb_a, pb_r - 0.115, 0.52), cyl(pb_a, pb_r - 0.195, 0.56), 0.030, BRASS, n=20)
    rod('Preburner igniter cap', cyl(pb_a, pb_r - 0.195, 0.56), cyl(pb_a, pb_r - 0.225, 0.575), 0.032, ANOD, n=6)
    # Preburner support bracket to the chamber.
    rod('Preburner support bracket', cyl(pb_a, 0.300, 0.47), cyl(pb_a, pb_r - 0.095, 0.47), 0.040, TITAN, n=8)
    lathe('Preburner chamber lug', disc_profile(0.060, 0.080, 0.005), ANOD, n=8, loc=cyl(pb_a, 0.302, 0.47))

    # High-pressure LOX duct: LOX volute -> main oxidizer valve -> preburner lower dome.
    lox_valve_pos = cyl(97.0, 0.705, 0.352)
    pipe_smooth('HP LOX duct pump to valve',
                [cyl(110.0, 0.800, 0.305), cyl(105.0, 0.800, 0.332), cyl(101.0, 0.755, 0.348), lox_valve_pos],
                0.058, STEEL, res=3, samples=9)
    pipe_smooth('HP LOX duct valve to preburner',
                [lox_valve_pos, cyl(88.0, 0.675, 0.360), cyl(80.0, 0.625, 0.368), cyl(75.0, 0.585, 0.372)],
                0.058, STEEL, res=3, samples=9)
    # Main oxidizer valve body + actuator.
    sphere('Main oxidizer valve body', lox_valve_pos, 0.092, INCONEL, n=32, zscale=0.88, nlat=10)
    rod('Main oxidizer valve inlet flange', lox_valve_pos - tangent(radians(97.0)) * 0.115, lox_valve_pos - tangent(radians(97.0)) * 0.070,
        0.079, ANOD, n=24)
    rod('Main oxidizer valve outlet flange', lox_valve_pos + tangent(radians(97.0)) * 0.070, lox_valve_pos + tangent(radians(97.0)) * 0.115,
        0.079, ANOD, n=24)
    # Pneumatic actuator standing up from the valve.
    av_base = lox_valve_pos + Vector((0, 0, 0.075))
    rod('Main oxidizer valve actuator stem', av_base, av_base + Vector((0, 0, 0.065)), 0.024, STEEL, n=20)
    lathe('Main oxidizer valve actuator', disc_profile(0.064, 0.190, 0.010), ANOD, n=28, loc=av_base + Vector((0, 0, 0.155)), sharp=0.40)
    lathe('Main oxidizer valve actuator cap', disc_profile(0.070, 0.024, 0.008), BRASS, n=28, loc=av_base + Vector((0, 0, 0.258)), sharp=0.40)

    # Hot gas duct: preburner dome -> turbine scroll.
    hot_gas_path = [cyl(75.0, 0.555, 0.720), cyl(84.0, 0.590, 0.745), cyl(99.0, 0.625, 0.700),
                    cyl(111.0, 0.655, 0.622), cyl(116.0, 0.665, 0.575)]
    pipe_smooth('Preburner hot gas duct', hot_gas_path, 0.070, GOLD, res=3, samples=10)
    clamp_on_curve('Preburner duct clamp 1', hot_gas_path, 0.33, 0.083, 0.030, STEEL, samples=10)
    clamp_on_curve('Preburner duct clamp 2', hot_gas_path, 0.72, 0.083, 0.030, STEEL, samples=10)

    # Turbine exhaust duct: turbine scroll -> injector dome (turbine exhaust returns to main chamber).
    exhaust_path = [cyl(120.0, 0.800, 0.535), cyl(108.0, 0.800, 0.560), cyl(96.0, 0.710, 0.665),
                    cyl(83.0, 0.560, 0.780), cyl(68.0, 0.405, 0.790), cyl(58.0, 0.285, 0.712)]
    pipe_smooth('Turbine exhaust duct', exhaust_path, 0.076, GOLD, res=3, samples=12)
    clamp_on_curve('Turbine exhaust duct clamp 1', exhaust_path, 0.27, 0.088, 0.030, STEEL, samples=12)
    clamp_on_curve('Turbine exhaust duct clamp 2', exhaust_path, 0.66, 0.088, 0.030, STEEL, samples=12)
    # Turbine inlet flange from the preburner duct, aligned on the actual duct centreline/tangent.
    clamp_on_curve('Turbine inlet flange', hot_gas_path, 0.92, 0.092, 0.034, INCONEL, samples=10, n=26)


def build_fuel_system():
    # Fuel pump discharge line: fuel volute -> around the back-left -> main fuel valve.
    fuel_valve_pos = cyl(255.0, 0.735, 0.555)
    fuel_line_path = [cyl(128.0, 0.790, 0.775), cyl(142.0, 0.815, 0.765), cyl(170.0, 0.835, 0.735),
                      cyl(205.0, 0.830, 0.690), cyl(232.0, 0.800, 0.630), cyl(248.0, 0.765, 0.580), fuel_valve_pos]
    pipe_smooth('Fuel pump discharge line', fuel_line_path, 0.044, STEEL, res=3, samples=10)
    for k, frac in enumerate((0.16, 0.40, 0.63)):
        clamp_on_curve(f'Fuel line clamp {k + 1}', fuel_line_path, frac, 0.056, 0.026, ANOD, samples=10, n=22)

    # Main fuel valve.
    sphere('Main fuel valve body', fuel_valve_pos, 0.082, INCONEL, n=30, zscale=0.90, nlat=10)
    rod('Main fuel valve inlet flange', fuel_valve_pos - tangent(radians(255.0)) * 0.100, fuel_valve_pos - tangent(radians(255.0)) * 0.062,
        0.070, ANOD, n=22)
    rod('Main fuel valve outlet flange', fuel_valve_pos + tangent(radians(255.0)) * 0.062, fuel_valve_pos + tangent(radians(255.0)) * 0.100,
        0.070, ANOD, n=22)
    av_base = fuel_valve_pos + Vector((0, 0, 0.072))
    rod('Main fuel valve stem', av_base, av_base + Vector((0, 0, 0.060)), 0.022, STEEL, n=18)
    lathe('Main fuel valve actuator', disc_profile(0.058, 0.175, 0.010), ANOD, n=26, loc=av_base + Vector((0, 0, 0.145)), sharp=0.40)
    lathe('Main fuel valve actuator cap', disc_profile(0.064, 0.022, 0.008), BRASS, n=26, loc=av_base + Vector((0, 0, 0.240)), sharp=0.40)

    # Fuel valve to chamber regen inlet manifold.
    regen_feed_path = [fuel_valve_pos, cyl(264.0, 0.680, 0.505), cyl(276.0, 0.570, 0.420),
                       cyl(284.0, 0.465, 0.280), cyl(288.0, 0.400, 0.115), cyl(290.0, 0.345, 0.010),
                       cyl(291.0, 0.292, -0.070), cyl(292.0, 0.263, -0.102)]
    pipe_smooth('Regen coolant feed line', regen_feed_path, 0.043, STEEL, res=3, samples=10)
    # Support strut lands on a real point and tangent of the descending regen line.
    regen_pts = catmull(regen_feed_path, 10)
    p_line = regen_pts[int(round(0.68 * (len(regen_pts) - 1)))]
    az_line = math.degrees(math.atan2(p_line.x, -p_line.y))
    wall_r = nozzle_wall_r(max(-0.10, min(0.42, p_line.z)))
    rod('Regen feed line support', cyl(az_line, wall_r + 0.012, p_line.z), p_line, 0.022, TITAN, n=8)
    clamp_on_curve('Regen feed support clamp', regen_feed_path, 0.68, 0.053, 0.032, ANOD, samples=10, n=22)

    # Regen outlet manifold -> injector dome return jumpers.
    pipe_smooth('Regen outlet jumper',
                [cyl(292.0, 0.332, 0.452), cyl(298.0, 0.385, 0.515), cyl(302.0, 0.405, 0.580),
                 cyl(300.0, 0.365, 0.630), cyl(296.0, 0.325, 0.650)],
                0.048, COPPER, res=3, samples=9)
    pipe_smooth('Regen outlet jumper 2',
                [cyl(258.0, 0.332, 0.452), cyl(248.0, 0.380, 0.470), cyl(244.0, 0.330, 0.585)],
                0.044, COPPER, res=2, samples=8)

    # Heat exchanger on the left-back side, bracket lands on the gimbal thrust-cone lower flange.
    he_pos = cyl(142.0, 0.600, 0.865)
    rod('Heat exchanger body', he_pos + Vector((0.0, 0.0, -0.125)), he_pos + Vector((0.0, 0.0, 0.125)), 0.052, STEEL, n=28)
    lathe('Heat exchanger top cap', disc_profile(0.060, 0.024, 0.008), BRASS, n=28, loc=he_pos + Vector((0, 0, 0.135)))
    lathe('Heat exchanger bottom cap', disc_profile(0.060, 0.024, 0.008), BRASS, n=28, loc=he_pos + Vector((0, 0, -0.135)))
    # Line A: top of heat exchanger -> dedicated boss on the injector dome (same side).
    he_line_a = [he_pos + Vector((0, 0, 0.145)), cyl(142.0, 0.560, 1.020), cyl(142.0, 0.420, 0.940),
                 cyl(142.0, 0.325, 0.840), cyl(142.0, 0.298, 0.755)]
    pipe_smooth('Heat exchanger line A', he_line_a, 0.016, BRASS, res=1, samples=9)
    rod('Heat exchanger line A injector boss', cyl(142.0, 0.286, 0.752), cyl(142.0, 0.322, 0.752), 0.026, BRASS, n=20)
    # Line B: bottom of heat exchanger -> turbine scroll sensing port.
    he_line_b = [he_pos + Vector((0, 0, -0.145)), cyl(138.0, 0.650, 0.690), cyl(134.0, 0.720, 0.600),
                 cyl(133.0, 0.715, 0.535)]
    pipe_smooth('Heat exchanger line B', he_line_b, 0.016, BRASS, res=1, samples=9)
    # Bracket to the thrust-cone lower flange (outer radius 0.258 at z~0.87).
    rod('Heat exchanger bracket', cyl(142.0, 0.252, 0.862), he_pos, 0.028, TITAN, n=8)
    lathe('Heat exchanger bracket collar', disc_profile(0.064, 0.050, 0.008), ANOD, n=24, loc=he_pos + Vector((0, 0, 0.0)), sharp=0.40)
    lathe('Heat exchanger bracket foot', disc_profile(0.036, 0.030, 0.006), ANOD, n=20,
          loc=cyl(142.0, 0.258, 0.862), rot=(pi / 2, 0, radians(142.0)))

    # Preburner fuel supply line: tee on top of main fuel valve -> preburner upper shell.
    pb_fuel_path = [fuel_valve_pos + Vector((0, 0, 0.060)), cyl(242.0, 0.700, 0.700), cyl(215.0, 0.660, 0.790),
                    cyl(180.0, 0.620, 0.830), cyl(140.0, 0.620, 0.840), cyl(105.0, 0.620, 0.770),
                    cyl(84.0, 0.600, 0.680), cyl(78.0, 0.585, 0.625)]
    pipe_smooth('Preburner fuel supply line', pb_fuel_path, 0.022, STEEL, res=2, samples=9)
    for k, frac in enumerate((0.28, 0.58)):
        clamp_on_curve(f'Preburner fuel line clamp {k + 1}', pb_fuel_path, frac, 0.031, 0.022, ANOD, samples=9, n=18)


def build_markings():
    # Engine data plates on the mounting ring inner wall / thrust cone.
    box_center = point(radians(35.0), 0.268, 0.968)  # on thrust cone surface approx r ~0.225
    # Simpler: two small plates on the lower flange of the gimbal thrust cone facing radially outward.
    for label, az, zc, txt, sz in (
        ('Engine data plate', 37.0, 1.000, 'FORGE-130', 0.021),
        ('Engine serial plate', 323.0, 1.000, 'MB  S/N 0001', 0.018),
    ):
        a = radians(az)
        p_face = 0.218
        # plate box tangent to cone
        o = mesh_obj(label, [(-0.095, -0.006, -0.030), (0.095, -0.006, -0.030), (0.095, 0.006, -0.030), (-0.095, 0.006, -0.030),
                             (-0.095, -0.006, 0.030), (0.095, -0.006, 0.030), (0.095, 0.006, 0.030), (-0.095, 0.006, 0.030)],
                     [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i0, (i0 + 1) % 4, 4 + (i0 + 1) % 4, 4 + i0) for i0 in range(4)],
                     ANOD, smooth=False)
        o.location = point(a, p_face + 0.012, zc)
        o.rotation_euler = (radians(-6.0), 0, a)
        md = o.modifiers.new('Machined edges', 'BEVEL')
        md.width = 0.004
        md.segments = 2
        text_obj(txt, a, p_face + 0.018, zc, sz, WHITE, extrude=0.0008)

    # C2 witness marks on the injector flange - restrained amber marks.
    for k, az in enumerate((10.0, 190.0)):
        a = radians(az)
        radial_hex(f'Injector witness mark {k + 1}', a, 0.420, 0.574, 0.010, 0.003, AMBER, dz=0.0)


def build_all():
    build_nozzle()
    build_injector_and_dome()
    build_thrust_structure()
    build_actuators()
    build_turbopump()
    build_preburner_and_hot_gas()
    build_fuel_system()
    build_markings()


# ----------------------------------------------------------------------------
# Bake, validate bounds, export
# ----------------------------------------------------------------------------
edit = b.data.collections.new('EDIT  engine_forge')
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
merged['thrust_axis'] = [0.0, 0.0, 1.0]
merged['engine_class'] = 'C2'
# Join keeps one material slot per unique material; no further slot surgery is needed.
b.ops.object.mode_set(mode='EDIT')
b.ops.mesh.select_all(action='SELECT')
b.ops.uv.smart_project(angle_limit=radians(58.0), island_margin=0.002, scale_to_bounds=True)
b.ops.object.mode_set(mode='OBJECT')
b.context.view_layer.update()

verts_w = [merged.matrix_world @ v.co for v in merged.data.vertices]
min_z = min(v.z for v in verts_w)
max_z = max(v.z for v in verts_w)
max_r = max(sqrt(v.x * v.x + v.y * v.y) for v in verts_w)
assert abs(min_z - BOT_Z) < 0.0003 and abs(max_z - TOP_Z) < 0.0003, (min_z, max_z)
assert max_r <= W / 2 + 0.0003, max_r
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
    'designation': 'MB-X3-ENG-ENGINE-FORGE-A',
    'engine_class': 'C2',
    'archetype': 'single-chamber oxygen-rich staged combustion kerolox (YF-100 class reconstruction)',
    'asset_glb': PART_ID + '.glb',
    'units': 'metres',
    'axes': {'up': '+Z', 'thrust': '+Z', 'nozzle_exit': '-Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'nozzle_exit': {'z_m': BOT_Z, 'radius_m': 0.892},
    'thrust_axis': [0.0, 0.0, 1.0],
    'gimbal': {'center_m': [0.0, 0.0, 1.205], 'bearing_radius_m': 0.132, 'cone_angle_deg': 42.0,
               'tvc_actuators': 2, 'tvc_azimuth_deg': [315.0, 45.0]},
    'main_components': [
        {'key': 'chamber_nozzle', 'description': 'Regeneratively cooled chamber + bell nozzle with carbon-carbon liner, exit lip, stiffener hoops'},
        {'key': 'injector_head', 'description': 'Main injector head / oxidizer dome with flange, igniter, pressure ports'},
        {'key': 'gimbal_and_thrust_frame', 'description': 'Top mounting ring, 4 tubular thrust struts, gimbal ball, trunnions, lower yoke and thrust cone'},
        {'key': 'tvc_actuators', 'description': '2 hydraulic TVC actuators in orthogonal planes (315 deg and 45 deg azimuth)'},
        {'key': 'turbopump', 'description': 'Dual-volute main turbopump: LOX pump (lower), turbine scroll (middle), kerosene pump (upper), inlets, bearing housings'},
        {'key': 'preburner', 'description': 'Oxidizer-rich preburner capsule at 75 deg with hot-gas duct to turbine'},
        {'key': 'high_pressure_ducting', 'description': 'HP LOX duct with main oxidizer valve; gold-insulated preburner hot-gas and turbine exhaust ducts'},
        {'key': 'fuel_and_regen', 'description': 'Fuel pump discharge line, main fuel valve, regen feed line, regen outlet jumper, heat exchanger, preburner fuel line'},
    ],
    'interfaces': {
        'upper_mount': {'z_m': 1.6, 'bolt_circle_radius_m': 1.108, 'bolts': 36},
        'fuel_inlet': {'azimuth_deg': 120.0, 'radius_m': PUMP_R, 'top_z_m': 1.076, 'nominal_bore_m': 0.124},
        'lox_inlet': {'azimuth_deg': 151.0, 'radius_m': 0.960, 'top_z_m': 1.084, 'nominal_bore_m': 0.152},
    },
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


area_light('Key softbox', (-3.8, -5.6, 4.8), 980, 4.5, (1.0, 0.90, 0.78))
area_light('Cool rim', (4.2, 2.8, 3.8), 1300, 4.0, (0.62, 0.78, 1.0))
area_light('Front fill', (1.8, -5.8, 1.0), 380, 3.5, (0.86, 0.91, 1.0))
area_light('Low kicker', (-4.3, -2.5, -2.4), 500, 3.2, (0.80, 0.87, 1.0))
area_light('Powerhead top', (0.0, -0.8, 4.2), 300, 2.5, (1.0, 0.93, 0.82), target=(0.0, 0.0, 0.7))

# Large matte floor far below the nozzle exit for a soft grounding shadow.
floor_mesh = b.data.meshes.new('Studio floor')
floor_mesh.from_pydata([(-30, -30, 0), (30, -30, 0), (30, 30, 0), (-30, 30, 0)], [], [(0, 1, 2, 3)])
floor_mat = material('Studio.Floor', (0.012, 0.016, 0.023), 0.0, 0.86)
floor_mesh.materials.append(floor_mat)
floor = studio_obj('Studio floor', floor_mesh, (0, 0, -1.61))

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


pose((3.45, -7.05, 2.55), (0.0, 0.0, 0.0), 56.0, 1500, 1200)
render('engine_forge')
pose((2.85, -3.55, 2.20), (0.22, -0.20, 0.56), 62.0, 1400, 1150)
render('engine_forge_powerhead')
pose((3.10, 6.85, 2.55), (0.0, 0.0, 0.22), 60.0, 1400, 1200)
render('engine_forge_rear')
pose((2.15, -4.2, 2.95), (0.15, -0.12, 0.40), 70.0, 1300, 1200)
floor.hide_render = True
render('engine_forge_upper')

b.context.preferences.filepaths.save_version = 0
b.ops.wm.save_as_mainfile(filepath=str(out / 'engine_forge.blend'), compress=True)
print('DONE', out, flush=True)
