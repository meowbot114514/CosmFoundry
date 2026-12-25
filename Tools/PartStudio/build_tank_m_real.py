"""Build realistic tank_m (2.5 m x 6.0 m LOX/RP-1 common-bulkhead tank, M1 #4).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_tank_m_real.py -- Art/CF25R/tank_m

Envelope: 2.5 m diameter x 6.0 m high, origin at centre, +Z = LOX / forward end,
-Z = RP-1 / aft end. LOX is forward (insulated white), RP-1 is aft (bare Al-Li with
stringers/ring frames), separated by an external common-bulkhead band near z=-0.30.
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
PART_ID = 'tank_m'
W, D, H = 2.5, 2.5, 6.0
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
scene.view_settings.exposure = -1.35  # diffuse-heavy matte palette needs lower studio exposure
scene.world = b.data.worlds.new('Tank Studio World')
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


AL = material('MB.AlLithium2195', (0.56, 0.57, 0.56), 0, 0.82)
FOAM = material('MB.CryoInsulation', (0.61, 0.585, 0.525), 0, 0.84)
TITAN = material('MB.Titanium6Al4V', (0.36, 0.38, 0.41), 0.25, 0.76)
ANOD = material('MB.AlAnodized7075', (0.11, 0.135, 0.17), 0.05, 0.74)
STEEL = material('MB.Steel17-7', (0.62, 0.64, 0.67), 0.7, 0.65)
DARK = material('MB.Gunmetal', (0.1, 0.105, 0.115), 0.05, 0.78)
AMBER = material('MB.AmberAnodized', (0.78, 0.34, 0.025), 0.05, 0.68)
WHITE = material('MB.MarkingWhite', (0.82, 0.8, 0.72), 0, 0.64)
BRASS = material('MB.Brass', (0.62, 0.44, 0.16), 0.75, 0.55)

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


def lathe(name, profile, mat, n=112, loc=(0, 0, 0), rot=None, smooth=True, sharp=0.50):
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


def catmull(points, samples=10):
    pts = [Vector(p) for p in points]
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


def pipe_smooth(name, waypoints, radius, mat, res=2, samples=10):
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


def radial_hex(name, a, r_face, z, rad, depth, mat, dx=0.0, dz=0.0):
    c = Vector(point(a, r_face + depth / 2, z)) + tangent(a) * dx + Vector((0, 0, dz))
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=c, rot=(pi / 2, 0, a), smooth=False)


def axial_hex(name, a, r, z, rad, depth, mat):
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=point(a, r, z), smooth=False)


def axial_bolt(name, a, r, z_base, sign=1, rad=0.024, h=0.014, mat=STEEL):
    # washer spans z_base .. z_base+0.004 outward, hex head reaches exactly z_base+0.004+h
    lathe(name + ' washer', disc_profile(rad * 1.22, 0.004, 0.001), DARK, n=16, loc=point(a, r, z_base + sign * 0.002))
    prof = [(0.0, -h / 2), (rad, -h / 2), (rad, h / 2), (0.0, h / 2)]
    lathe(name, prof, mat, n=6, loc=point(a, r, z_base + sign * (0.004 + h / 2)), smooth=False)


def collar_ring(name, az_deg, r_center, z, r_in, r_out, h, mat):
    """Clamp collar around a vertical pipe at fixed (az, r_center, z)."""
    return lathe(name, [(r_in, z - h / 2), (r_out, z - h / 2 + 0.004), (r_out, z + h / 2 - 0.004), (r_in, z + h / 2)],
                 mat, n=28, loc=(sin(radians(az_deg)) * r_center, -cos(radians(az_deg)) * r_center, 0.0), sharp=0.36)


# ----------------------------------------------------------------------------
# Tank dimensions
# ----------------------------------------------------------------------------
R_BARREL = 1.165
Z_BARREL = 2.680
DOME_DEPTH = 0.045
Z_APEX = Z_BARREL + DOME_DEPTH  # 2.725 (shallow end bulkhead crown)
FOAM_R = 1.175
COMMON_Z = -0.300
Z_DOME_RING_INNER = 0.800
RING_TOP = 2.982


def dome_z_top(r):
    r = max(0.0, min(R_BARREL, r))
    return Z_BARREL + DOME_DEPTH * sqrt(max(0.0, 1.0 - (r / R_BARREL) ** 2))


def dome_frame(az_deg, r, top=True, extra=0.0):
    az = radians(az_deg)
    radial = Vector((sin(az), -cos(az), 0.0))
    dzdr = -DOME_DEPTH * r / (R_BARREL * R_BARREL * sqrt(max(1e-5, 1.0 - (r / R_BARREL) ** 2)))
    normal = Vector((radial.x * (-dzdr), radial.y * (-dzdr), 1.0 if top else -1.0)).normalized()
    center = Vector(point(az, r, dome_z_top(r) if top else -dome_z_top(r))) + normal * extra
    x_axis = Vector((cos(az), sin(az), 0.0))
    y_axis = normal.cross(x_axis)
    return frame_at(center, x_axis, y_axis, normal), center, x_axis, y_axis, normal


# ----------------------------------------------------------------------------
# Structure
# ----------------------------------------------------------------------------
def build_end_rings():
    ring_top = [(0.800, 2.680), (1.220, 2.680), (1.242, 2.692), (1.242, 2.955),
                (1.225, RING_TOP), (0.820, RING_TOP), (0.800, 2.965)]
    ring_bot = mirror_z(ring_top)
    lathe('Upper LOX interface ring', ring_top, AL, n=128, sharp=0.38)
    lathe('Lower RP-1 interface ring', ring_bot, AL, n=128, sharp=0.38)
    for i, a in enumerate(angles(32, radians(5.625))):
        axial_bolt(f'Upper ring bolt {i + 1:02d}', a, 1.110, RING_TOP, sign=+1, rad=0.024, h=0.014, mat=STEEL)
        axial_bolt(f'Lower ring bolt {i + 1:02d}', a, 1.110, -RING_TOP, sign=-1, rad=0.024, h=0.014, mat=STEEL)
    # Eight hold-down / handling lugs per ring.
    for i, a in enumerate(angles(8, radians(22.5))):
        box_at(f'Upper ring lug {i + 1:02d}', a, 1.224, 2.835, 0.062, 0.048, 0.150, TITAN, bevel=0.010)
        box_at(f'Lower ring lug {i + 1:02d}', a, 1.224, -2.835, 0.062, 0.048, 0.150, TITAN, bevel=0.010)
        radial_hex(f'Upper lug screw {i + 1:02d}', a, 1.248, 2.835, 0.009, 0.001, DARK)
        radial_hex(f'Lower lug screw {i + 1:02d}', a, 1.248, -2.835, 0.009, 0.001, DARK)


def build_domes():
    # Shallow end bulkheads: the tank reads as a straight column with only a
    # light crown (0.045 m) recessed inside the 0.30 m end rings.
    radii = [0.0, 0.16, 0.34, 0.52, 0.68, 0.82, 0.94, 1.03, 1.10, R_BARREL]
    outer = [(r, dome_z_top(r)) for r in radii]
    inner = [(max(0.0, r - 0.040), dome_z_top(r) - 0.035) for r in reversed(radii[1:])] + [(0.0, Z_APEX - 0.070)]
    top_profile = outer + inner
    lathe('LOX forward bulkhead (insulated)', top_profile, FOAM, n=112, sharp=0.62)
    lathe('RP-1 aft bulkhead (bare Al-Li)', mirror_z(top_profile), AL, n=112, sharp=0.45)

    # Foam bulkhead concentric panel seams (visible inside the top ring recess).
    for rc in (0.34, 0.64):
        r0, r1 = rc - 0.009, rc + 0.009
        prof = [(r0 - 0.002, dome_z_top(r0) - 0.006), (r1 + 0.002, dome_z_top(r1) - 0.006),
                (r1 + 0.002, dome_z_top(r1) + 0.002), (r0 - 0.002, dome_z_top(r0) + 0.002)]
        lathe(f'LOX bulkhead seam r={rc:.2f}', prof, ANOD, n=112, sharp=0.34)

    # Weld lands on the bare RP-1 bulkhead.
    for rc in (0.34, 0.64):
        r0, r1 = rc - 0.007, rc + 0.007
        zb0, zb1 = -dome_z_top(r0), -dome_z_top(r1)
        prof = [(r0 - 0.002, zb0 - 0.002), (r1 + 0.002, zb1 - 0.002),
                (r1 + 0.002, zb1 + 0.008), (r0 - 0.002, zb0 + 0.008)]
        lathe(f'RP-1 bulkhead weld land r={rc:.2f}', prof, STEEL, n=112, sharp=0.34)

    # Central LOX service port rising from the bulkhead crown, contained below the top ring plane.
    port = [(0.0, Z_APEX), (0.188, Z_APEX), (0.204, Z_APEX + 0.012), (0.204, 2.845),
            (0.190, 2.862), (0.178, 2.875), (0.086, 2.875), (0.086, 2.930),
            (0.106, 2.948), (0.106, 2.970), (0.0, 2.978)]
    lathe('LOX service port', port, STEEL, n=72, sharp=0.40)
    for i, a in enumerate(angles(8, radians(22.5))):
        axial_hex(f'Service port bolt {i + 1}', a, 0.132, 2.882, 0.014, 0.012, DARK)
    # Central RP-1 drain plug under the aft bulkhead.
    plug = [(0.0, -Z_APEX), (0.188, -Z_APEX), (0.204, -2.737), (0.204, -2.845),
            (0.180, -2.865), (0.0, -2.875)]
    lathe('RP-1 drain plug', plug, TITAN, n=72, sharp=0.40)

    # Two vent / relief valve assemblies on the LOX bulkhead (inside the top ring recess).
    for i, (az, rr) in enumerate(((132.0, 0.46), (228.0, 0.46)), start=1):
        F, c, x, y, n = dome_frame(az, rr, top=True, extra=-0.004)
        base = lathe(f'LOX vent valve {i} base', disc_profile(0.070, 0.032, 0.008), TITAN, n=28)
        place(base, F, dz=0.010)
        stem = lathe(f'LOX vent valve {i} body', disc_profile(0.038, 0.095, 0.008), STEEL, n=24)
        place(stem, F, dz=0.072)
        bonnet = lathe(f'LOX vent valve {i} bonnet', disc_profile(0.052, 0.030, 0.008), ANOD, n=24)
        place(bonnet, F, dz=0.132)
        wheel = lathe(f'LOX vent valve {i} cap', disc_profile(0.060, 0.016, 0.004), BRASS, n=24)
        place(wheel, F, dz=0.155)


def build_barrel():
    # Straight load-bearing Al-Li barrel, z = -2.680..+2.680.
    lathe('Al-Li barrel',
          [(R_BARREL - 0.050, -Z_BARREL), (R_BARREL - 0.004, -Z_BARREL), (R_BARREL, -Z_BARREL + 0.006),
           (R_BARREL, Z_BARREL - 0.006), (R_BARREL - 0.004, Z_BARREL), (R_BARREL - 0.050, Z_BARREL)],
          AL, n=112, sharp=0.38)

    # LOX spray-on foam insulation shell (straight, up to the top bulkhead edge).
    z0, z1 = -0.218, Z_BARREL
    lathe('LOX foam insulation',
          [(R_BARREL - 0.004, z0), (FOAM_R - 0.003, z0 + 0.008), (FOAM_R, z0 + 0.016),
           (FOAM_R, z1 - 0.010), (FOAM_R - 0.003, z1 - 0.003), (R_BARREL - 0.004, z1)],
          FOAM, n=112, sharp=0.48)
    for zc in (0.30, 1.15, 2.00):
        lathe(f'LOX foam ring seam z={zc:.2f}',
              [(FOAM_R - 0.010, zc - 0.012), (FOAM_R + 0.003, zc - 0.006),
               (FOAM_R + 0.003, zc + 0.006), (FOAM_R - 0.010, zc + 0.012)],
              ANOD, n=112, sharp=0.34)
    for i, a in enumerate(angles(12, radians(15.0))):
        rod(f'LOX foam vertical seam {i + 1:02d}', point(a, FOAM_R + 0.001, -0.12),
            point(a, FOAM_R + 0.001, 2.56), 0.0040, ANOD, n=8, chamfer=0.0012)

    # Two bolted access panels on the LOX insulation.
    for idx, (az, zc, w, h) in enumerate(((312.0, 1.45, 0.26, 0.34), (122.0, 0.52, 0.25, 0.30)), start=1):
        F, center, x, y, n = radial_frame(az, zc, FOAM_R, extra=0.001)
        panel = rounded_rect_prism(f'LOX access panel {idx}', w, h, 0.026, 0.028, AL, bevel=0.008)
        place(panel, F, dz=0.0)
        inner = rounded_rect_prism(f'LOX access panel {idx} cover', w - 0.040, h - 0.040, 0.032, 0.020, FOAM, bevel=0.007)
        place(inner, F, dz=0.006)
        for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
            bolt = lathe(f'LOX access panel {idx} bolt {k + 1}', disc_profile(0.010, 0.012, 0.002), STEEL, n=6, smooth=False)
            place(bolt, F, dx=sx * (w / 2 - 0.020), dy=sy * (h / 2 - 0.020), dz=0.017)
        handle = rounded_rect_prism(f'LOX access panel {idx} pull', 0.075, 0.022, 0.016, 0.010, ANOD, bevel=0.004)
        place(handle, F, dx=0.0, dy=-h * 0.24, dz=0.030)

    # RP-1 bare barrel: 24 longitudinal hat-stringers between the common band and bottom ring.
    for i, a in enumerate(angles(24, radians(7.5))):
        box_at(f'RP-1 stringer {i + 1:02d}', a, R_BARREL + 0.0105, -1.470, 0.020, 0.026, 2.120, AL, bevel=0.004, segments=1)
    for zc in (-2.360, -1.560, -0.800):
        lathe(f'RP-1 ring frame z={zc:.2f}',
              [(R_BARREL - 0.007, zc - 0.038), (R_BARREL + 0.016, zc - 0.038), (R_BARREL + 0.030, zc - 0.026),
               (R_BARREL + 0.030, zc + 0.026), (R_BARREL + 0.016, zc + 0.038), (R_BARREL - 0.007, zc + 0.038)],
              AL, n=112, sharp=0.38)
        for k, a in enumerate(angles(24, radians(7.5))):
            radial_hex(f'RP-1 ring frame rivet z={zc:.2f} {k + 1:02d}', a, R_BARREL + 0.030, zc, 0.008, 0.004, DARK)
    for zc in (-2.060, -1.180):
        lathe(f'RP-1 circumferential weld z={zc:.2f}',
              [(R_BARREL - 0.004, zc - 0.008), (R_BARREL + 0.004, zc - 0.005),
               (R_BARREL + 0.004, zc + 0.005), (R_BARREL - 0.004, zc + 0.008)],
              STEEL, n=112, sharp=0.34)


def build_common_bulkhead_band():
    band = [(R_BARREL - 0.010, COMMON_Z - 0.070), (1.213, COMMON_Z - 0.070), (1.237, COMMON_Z - 0.052),
            (1.237, COMMON_Z + 0.052), (1.213, COMMON_Z + 0.070), (R_BARREL - 0.010, COMMON_Z + 0.070)]
    lathe('Common bulkhead external band', band, TITAN, n=112, sharp=0.38)
    # Bolt circle around the band, skipping the pipe pass-through sector.
    for i, a in enumerate(angles(24, 0.0)):
        deg = (math.degrees(a) + 360.0) % 360.0
        if 26.0 <= deg <= 80.0:
            continue
        radial_hex(f'Common bulkhead band bolt {i + 1:02d}', a, 1.237, COMMON_Z, 0.011, 0.008, DARK)
    # Amber index marks around the band.
    for i, az in enumerate((112.0, 152.0, 192.0, 232.0, 270.0), start=1):
        box_at(f'Common bulkhead index {i}', radians(az), 1.239, COMMON_Z, 0.048, 0.014, 0.070, AMBER, bevel=0.003, segments=1)

    # Pipe pass-through blocks (downcomer at 38 deg, press lines at 70 deg).
    box_at('Downcomer pass-through block', radians(38.0), 1.207, COMMON_Z, 0.155, 0.082, 0.150, ANOD, bevel=0.016, segments=2)
    collar_ring('Downcomer band collar', 38.0, 1.176, COMMON_Z, 0.052, 0.069, 0.050, DARK)
    box_at('Press line pass-through block', radians(70.0), 1.204, COMMON_Z, 0.120, 0.072, 0.132, ANOD, bevel=0.014, segments=2)
    collar_ring('LOX press line band collar', 68.0, 1.176, COMMON_Z, 0.023, 0.036, 0.036, DARK)
    collar_ring('RP-1 press line band collar', 72.0, 1.176, COMMON_Z, 0.021, 0.034, 0.036, DARK)


def build_plumbing():
    # ---- Main LOX downcomer on the RP-1 side (az 38 deg) ----
    dc_az, dc_r = 38.0, 1.176
    dc_path = [cyl(dc_az, dc_r, COMMON_Z - 0.02), cyl(dc_az, dc_r, -0.55), cyl(dc_az, dc_r, -1.45),
               cyl(dc_az, dc_r, -2.30), cyl(dc_az, 1.10, -2.50), cyl(dc_az, 0.72, -2.585),
               cyl(dc_az, 0.70, -2.708)]
    pipe_smooth('LOX downcomer', dc_path, 0.054, STEEL, res=3, samples=12)
    # Insulation sleeves on the straight portion (white), then stainless clamp bands.
    dc_clamp_z = (-1.06, -1.94)
    for k, zc in enumerate(dc_clamp_z):
        lathe(f'Downcomer insulation sleeve {k + 1}', disc_profile(0.060, 0.36, 0.012), FOAM, n=28, loc=cyl(dc_az, dc_r, zc))
    for k, zc in enumerate(dc_clamp_z):
        collar_ring(f'Downcomer clamp band {k + 1}', dc_az, dc_r, zc, 0.060, 0.069, 0.034, DARK)
        box_at(f'Downcomer clamp bracket {k + 1}', radians(dc_az), 1.185, zc, 0.092, 0.070, 0.044, ANOD, bevel=0.007, segments=2)
        radial_hex(f'Downcomer clamp screw {k + 1}', radians(dc_az), 1.220, zc + 0.012, 0.008, 0.004, STEEL)
    # Upper joint flange + lower bulkhead port.
    lathe('Downcomer upper collar', disc_profile(0.067, 0.040, 0.008), TITAN, n=28, loc=cyl(dc_az, dc_r, -0.50))
    Fd, *_ = dome_frame(dc_az, 0.70, top=False, extra=-0.004)
    port_disc = lathe('LOX downcomer lower bulkhead port', disc_profile(0.078, 0.036, 0.008), STEEL, n=30)
    place(port_disc, Fd, dz=0.008)
    # Elbow flange near the bottom bend.
    lathe('Downcomer elbow flange', disc_profile(0.068, 0.030, 0.008), ANOD, n=26, loc=cyl(dc_az, 1.158, -2.27))

    # ---- LOX pressurant / vent line on the LOX section (az 68 deg) ----
    # Runs up the straight foam barrel and enters the underside of the top interface ring
    # (ring manifold feed; the top bulkhead recess is serviced from above).
    lp_az, lp_r = 68.0, 1.176
    lp_path = [cyl(lp_az, 1.160, 2.690), cyl(lp_az, lp_r, 2.590), cyl(lp_az, lp_r, 1.900),
               cyl(lp_az, lp_r, 1.100), cyl(lp_az, lp_r, 0.300), cyl(lp_az, lp_r, COMMON_Z - 0.02)]
    pipe_smooth('LOX pressurant line', lp_path, 0.024, STEEL, res=2, samples=12)
    lathe('LOX pressurant line top union', disc_profile(0.042, 0.024, 0.004), TITAN, n=24, loc=cyl(lp_az, 1.168, 2.642))
    for k, zc in enumerate((1.76, 1.06, 0.36)):
        box_at(f'LOX pressurant clamp bracket {k + 1}', radians(lp_az), 1.185, zc, 0.062, 0.062, 0.034, ANOD, bevel=0.006, segments=2)
        collar_ring(f'LOX pressurant clamp {k + 1}', lp_az, lp_r, zc, 0.024, 0.034, 0.024, DARK)

    # ---- RP-1 pressurant line on the RP-1 side (az 72 deg) ----
    rp_az, rp_r = 72.0, 1.176
    rp_path = [cyl(rp_az, rp_r, COMMON_Z - 0.02), cyl(rp_az, rp_r, -0.90), cyl(rp_az, rp_r, -1.55),
               cyl(rp_az, rp_r, -2.10), cyl(rp_az, 1.10, -2.55), cyl(rp_az, 0.74, -2.62),
               cyl(rp_az, 0.66, -2.710)]
    pipe_smooth('RP-1 pressurant line', rp_path, 0.022, STEEL, res=2, samples=12)
    Fr, *_ = dome_frame(rp_az, 0.66, top=False, extra=-0.004)
    rp_end = lathe('RP-1 pressurant bulkhead boss', disc_profile(0.040, 0.030, 0.008), TITAN, n=24)
    place(rp_end, Fr, dz=0.008)
    for k, zc in enumerate((-0.72, -1.22, -1.72)):
        box_at(f'RP-1 pressurant clamp bracket {k + 1}', radians(rp_az), 1.185, zc, 0.058, 0.062, 0.032, ANOD, bevel=0.006, segments=2)
        collar_ring(f'RP-1 pressurant clamp {k + 1}', rp_az, rp_r, zc, 0.022, 0.032, 0.022, DARK)

    # ---- Cable raceway on the front-left (az 300 deg) ----
    ra = radians(300.0)
    box_at('Cable raceway', ra, 1.185, 0.0, 0.105, 0.050, 4.400, ANOD, bevel=0.010, segments=2)
    for k, zc in enumerate((-1.95, -1.30, -0.66, 0.62, 1.30, 1.95)):
        box_at(f'Cable raceway strap {k + 1}', ra, 1.190, zc, 0.126, 0.058, 0.034, AL, bevel=0.006, segments=2)
        radial_hex(f'Cable raceway strap screw {k + 1}', ra, 1.219, zc, 0.008, 0.004, DARK)
    # Small junction boxes at both raceway ends.
    for k, zc in enumerate((-2.26, 2.26), start=1):
        box_at(f'Raceway junction box {k}', ra, 1.192, zc, 0.135, 0.066, 0.110, ANOD, bevel=0.012, segments=2)
        radial_hex(f'Raceway junction screw {k}', ra, 1.225, zc, 0.010, 0.005, STEEL)


def build_labels():
    # LOX section plaque (on foam, front az 0).
    Fl, *_ = radial_frame(0.0, 0.880, FOAM_R, extra=-0.002)
    lox_plate = rounded_rect_prism('LOX label plate', 0.370, 0.150, 0.050, 0.024, ANOD, bevel=0.008)
    place(lox_plate, Fl)
    local_text('LOX', Fl, 0.0, 0.014, 0.0262, 0.092, WHITE)
    strip = rounded_rect_prism('LOX label amber strip', 0.100, 0.018, 0.007, 0.006, AMBER, bevel=0.001)
    place(strip, Fl, dy=-0.048, dz=0.027)
    for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
        bolt = lathe(f'LOX label bolt {k + 1}', disc_profile(0.008, 0.010, 0.002), STEEL, n=6, smooth=False)
        place(bolt, Fl, dx=sx * 0.158, dy=sy * 0.052, dz=0.027)

    # RP-1 section plaque (bare barrel, front az 0, between ring frames).
    Fr, *_ = radial_frame(0.0, -1.050, R_BARREL + 0.004, extra=-0.002)
    rp_plate = rounded_rect_prism('RP-1 label plate', 0.390, 0.155, 0.052, 0.024, ANOD, bevel=0.008)
    place(rp_plate, Fr)
    local_text('RP-1', Fr, 0.0, 0.014, 0.0272, 0.090, WHITE)
    strip2 = rounded_rect_prism('RP-1 label amber strip', 0.110, 0.018, 0.007, 0.006, AMBER, bevel=0.001)
    place(strip2, Fr, dy=-0.050, dz=0.028)
    for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
        bolt = lathe(f'RP-1 label bolt {k + 1}', disc_profile(0.008, 0.010, 0.002), STEEL, n=6, smooth=False)
        place(bolt, Fr, dx=sx * 0.166, dy=sy * 0.054, dz=0.028)

    # Small orientation stripe + arrow above the common bulkhead label.
    Fs, *_ = radial_frame(0.0, -0.470, R_BARREL + 0.004, extra=-0.001)
    arrow = rounded_rect_prism('RP-1 flow arrow', 0.035, 0.110, 0.014, 0.012, AMBER, bevel=0.003)
    place(arrow, Fs, dy=-0.016, dz=0.010)
    head = rounded_rect_prism('RP-1 flow arrow head', 0.085, 0.055, 0.014, 0.018, AMBER, bevel=0.003)
    place(head, Fs, dy=0.062, dz=0.010)
    # "NO STEP" / handling strip above LOX label.
    handle = rounded_rect_prism('LOX handling strip', 0.250, 0.022, 0.008, 0.006, AMBER, bevel=0.001)
    Fh, *_ = radial_frame(0.0, 1.000, FOAM_R, extra=-0.001)
    place(handle, Fh, dz=0.006)


def build_all():
    build_end_rings()
    build_domes()
    build_barrel()
    build_common_bulkhead_band()
    build_plumbing()
    build_labels()


# ----------------------------------------------------------------------------
# Bake, validate, export
# ----------------------------------------------------------------------------
edit = b.data.collections.new('EDIT  tank_m')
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
    'designation': 'MB-X3-TNK-TANK-M6-A',
    'variant': 'M6',
    'archetype': '2.5 m kerolox common-bulkhead stage tank (LOX forward / RP-1 aft)',
    'asset_glb': PART_ID + '.glb',
    'units': 'metres',
    'axes': {'up': '+Z', 'forward': '+Z', 'aft': '-Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'top_node_m': [0.0, 0.0, TOP_Z],
    'bottom_node_m': [0.0, 0.0, BOT_Z],
    'propellant_layout': {
        'oxidizer': 'LOX', 'fuel': 'RP-1',
        'oxidizer_section': {'z_m': [COMMON_Z, TOP_Z], 'insulation': 'spray-on foam (white)'},
        'fuel_section': {'z_m': [BOT_Z, COMMON_Z], 'insulation': 'none (bare Al-Li, stringers + ring frames)'},
        'common_bulkhead_station_z_m': COMMON_Z,
    },
    'interfaces': {
        'top_ring': {'z_m': [2.680, RING_TOP], 'inner_radius_m': 0.800, 'outer_radius_m': 1.242, 'bolts': 32, 'lug_count': 8, 'top_face_z_m': 3.000},
        'bottom_ring': {'z_m': [-RING_TOP, -2.680], 'inner_radius_m': 0.800, 'outer_radius_m': 1.242, 'bolts': 32, 'lug_count': 8, 'bottom_face_z_m': -3.000},
        'lox_bulkhead_service_port': {'z_m': 2.978, 'type': 'central service port + 2 vent/relief valves on shallow recessed bulkhead'},
        'lox_downcomer': {'azimuth_deg': 38.0, 'tube_radius_m': 0.054, 'from_z_m': COMMON_Z, 'to_bulkhead_radius_m': 0.70},
    },
    'main_components': [
        {'key': 'barrel', 'description': 'Straight 2.33 m diameter Al-Li barrel, z=-2.68..+2.68 (columnar stage tank)'},
        {'key': 'lox_forward_section', 'description': 'Shallow LOX forward bulkhead + straight spray-on foam insulated barrel, seams, access panels, LOX plaque'},
        {'key': 'common_bulkhead', 'description': 'External common-bulkhead band at z=-0.300, 24 bolt positions, amber indices, pipe pass-through blocks'},
        {'key': 'rp1_aft_section', 'description': 'Bare Al-Li RP-1 straight barrel with 24 stringers, 3 ring frames, weld lands, RP-1 plaque; shallow aft bulkhead'},
        {'key': 'end_rings', 'description': 'Upper/lower 1.242 m radius interface rings (flush end collars) with 32 bolts each and 8 handling lugs'},
        {'key': 'plumbing', 'description': 'LOX downcomer (az 38), LOX vent/pressurant line (az 68), RP-1 pressurant line (az 72), cable raceway (az 300)'},
        {'key': 'bulkhead_hardware', 'description': 'Central LOX service port, 2 vent/relief valves, RP-1 drain plug, pipe bulkhead ports'},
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


area_light('Key softbox', (-4.5, -6.2, 5.6), 1400, 5.0, (1.0, 0.90, 0.78), target=(0, 0, 0.5))
area_light('Cool rim', (4.8, 3.4, 4.2), 1650, 4.2, (0.62, 0.78, 1.0), target=(0, 0, 0.5))
area_light('Front fill', (2.0, -6.8, 0.4), 520, 4.0, (0.86, 0.91, 1.0), target=(0, 0, 0))
area_light('Low kicker', (-4.5, -3.0, -3.6), 520, 3.5, (0.80, 0.87, 1.0), target=(0, 0, -1.2))
area_light('Top fill', (0.8, -1.0, 6.4), 520, 3.0, (1.0, 0.93, 0.82), target=(0, 0, 1.4))
area_light('Rear fill', (-4.6, 8.2, 4.2), 900, 4.2, (0.92, 0.94, 1.0), target=(0, 0, 0.4))

floor_mesh = b.data.meshes.new('Studio floor')
floor_mesh.from_pydata([(-30, -30, 0), (30, -30, 0), (30, 30, 0), (-30, 30, 0)], [], [(0, 1, 2, 3)])
floor_mat = material('Studio.Floor', (0.013, 0.018, 0.026), 0.0, 0.86)
floor_mesh.materials.append(floor_mat)
floor = studio_obj('Studio floor', floor_mesh, (0, 0, -3.001))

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


pose((5.10, -9.25, 2.75), (0.0, 0.0, 0.05), 58.0, 1250, 1600)
render('tank_m')
pose((2.30, -3.45, 0.32), (0.0, -0.25, -0.28), 64.0, 1400, 1150)
render('tank_m_common')
pose((1.10, -1.65, 5.55), (0.0, 0.0, 2.05), 62.0, 1300, 1300)
render('tank_m_top')
pose((-4.90, 8.55, 2.45), (0.0, 0.0, 0.05), 56.0, 1250, 1550)
floor.hide_render = True
render('tank_m_rear')

b.context.preferences.filepaths.save_version = 0
b.ops.wm.save_as_mainfile(filepath=str(out / 'tank_m.blend'), compress=True)
print('DONE', out, flush=True)
