"""Build realistic pod_mk2 conical 3-crew capsule (M1 #3).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_pod_mk2_real.py -- Art/CF25R/pod_mk2

Envelope: 2.5 m diameter x 2.6 m high, origin at centre, +Z toward the docking/forward end,
-Z toward the ablative heat shield. This is the legacy part_id `pod_mk2` (Mk2 Lander Can)
re-authored as a conical crew capsule per the 2026-12-24 identity decision.
"""
import bpy as b
import bmesh
import json
import math
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt, atan2
from mathutils import Vector, Matrix

out = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
out.mkdir(parents=True, exist_ok=True)
PART_ID = 'pod_mk2'
W, D, H = 2.5, 2.5, 2.6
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
scene.world = b.data.worlds.new('Capsule Studio World')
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


CERAMIC = material('MB.CeramicWhite', (0.575, 0.555, 0.505), 0.08, 0.43)
ABLATOR = material('MB.Ablator', (0.055, 0.044, 0.036), 0.02, 0.88)
AL = material('MB.AlLithium2195', (0.42, 0.45, 0.44), 0.85, 0.38)
ANOD = material('MB.AlAnodized7075', (0.105, 0.130, 0.165), 0.62, 0.42)
TITAN = material('MB.Titanium6Al4V', (0.31, 0.33, 0.36), 0.82, 0.40)
STEEL = material('MB.Steel17-7', (0.58, 0.60, 0.63), 0.92, 0.25)
DARK = material('MB.Gunmetal', (0.036, 0.042, 0.052), 0.72, 0.33)
GLASS = material('MB.SapphireGlass', (0.018, 0.052, 0.095), 0.30, 0.07)
AMBER = material('MB.AmberAnodized', (0.78, 0.34, 0.025), 0.46, 0.28)
RED = material('MB.SafetyRed', (0.58, 0.035, 0.022), 0.38, 0.30)
WHITE = material('MB.MarkingWhite', (0.82, 0.80, 0.72), 0.08, 0.52)

# ----------------------------------------------------------------------------
# Geometry helpers
# ----------------------------------------------------------------------------
group = None


def point(a, r, z):
    return (r * sin(a), -r * cos(a), z)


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


def axial_bolt(name, a, r, z_base, sign=1, rad=0.018, h=0.010, mat=STEEL, washer=True):
    if washer:
        axial_disc(name + ' washer', a, r, z_base + sign * 0.0015, rad * 1.22, 0.003, DARK, n=16)
    hex_axial(name, a, r, z_base + sign * (0.003 + h / 2), rad, h, mat)


def radial_disc(name, a, r_face, z, rad, depth, mat, n=20, dx=0.0, dz=0.0):
    c = Vector(point(a, r_face + depth / 2, z)) + Vector((cos(a), sin(a), 0.0)) * dx + Vector((0, 0, dz))
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=c, rot=(pi / 2, 0, a))


def radial_hex(name, a, r_face, z, rad, depth, mat, dx=0.0, dz=0.0):
    c = Vector(point(a, r_face + depth / 2, z)) + Vector((cos(a), sin(a), 0.0)) * dx + Vector((0, 0, dz))
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=c, rot=(pi / 2, 0, a), smooth=False)


def frame_at(origin, x_axis, y_axis, z_axis):
    return Matrix((
        (x_axis.x, y_axis.x, z_axis.x, origin.x),
        (x_axis.y, y_axis.y, z_axis.y, origin.y),
        (x_axis.z, y_axis.z, z_axis.z, origin.z),
        (0.0, 0.0, 0.0, 1.0),
    ))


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


def rod(name, p1, p2, rad, mat, n=16, chamfer=0.002):
    p1 = Vector(p1)
    p2 = Vector(p2)
    d = p2 - p1
    if d.length < 1e-6:
        return None
    c = min(chamfer, d.length * 0.2, rad * 0.25)
    o = lathe(name, disc_profile(rad, d.length, c), mat, n=n, loc=(p1 + p2) * 0.5)
    o.rotation_euler = d.to_track_quat('Z', 'Y').to_euler()
    return o


# ----------------------------------------------------------------------------
# Capsule dimensions: blunt conical flank + wide rounded shoulder + forward bay
# ----------------------------------------------------------------------------
# Geometry follows the Apollo/Orion lesson from NASA NTRS and the ESA Orion blueprint:
# a short, wide blunt cone plus a substantial forward bay, not a tall slender cone.
Z_CONE_BOT = -0.952
Z_SHOULDER = 0.640      # end of the tapered flank / start of shoulder roll
Z_BAY = 0.790           # end of shoulder roll / start of cylindrical forward bay
Z_BAY_TOP = 1.020       # top of the forward bay (inside docking collar)
R_BASE = 1.175
R_SHOULDER = 0.680
R_BAY = 0.620
SHOULDER_P = 1.08


def smooth01(t):
    t = max(0.0, min(1.0, t))
    return 3.0 * t * t - 2.0 * t * t * t


def cone_r(z):
    """Outer radius from base through the tapered flank, rounded shoulder and forward bay."""
    if z <= Z_SHOULDER:
        t = max(0.0, min(1.0, (Z_SHOULDER - z) / (Z_SHOULDER - Z_CONE_BOT)))
        return R_SHOULDER + (R_BASE - R_SHOULDER) * (t ** SHOULDER_P)
    if z <= Z_BAY:
        s = max(0.0, min(1.0, (z - Z_SHOULDER) / (Z_BAY - Z_SHOULDER)))
        return R_SHOULDER + (R_BAY - R_SHOULDER) * smooth01(s)
    return R_BAY


def cone_slope(z):
    """dr/dz of the outer profile (negative on the flank, zero at shoulder/bay)."""
    if z <= Z_SHOULDER:
        t = max(1e-4, min(1.0, (Z_SHOULDER - z) / (Z_SHOULDER - Z_CONE_BOT)))
        return -(R_BASE - R_SHOULDER) * SHOULDER_P * (t ** (SHOULDER_P - 1.0)) / (Z_SHOULDER - Z_CONE_BOT)
    if z <= Z_BAY:
        s = max(0.0, min(1.0, (z - Z_SHOULDER) / (Z_BAY - Z_SHOULDER)))
        return (R_BAY - R_SHOULDER) * 6.0 * s * (1.0 - s) / (Z_BAY - Z_SHOULDER)
    return 0.0


def cone_frame(az_deg, z, extra=0.0):
    az = radians(az_deg)
    radial = Vector((sin(az), -cos(az), 0.0))
    normal = (radial - Vector((0.0, 0.0, cone_slope(z)))).normalized()
    x_axis = Vector((cos(az), sin(az), 0.0))
    y_axis = normal.cross(x_axis)  # up along the curved flank
    center = radial * cone_r(z) + Vector((0.0, 0.0, z)) + normal * extra
    return frame_at(center, x_axis, y_axis, normal), center, x_axis, y_axis, normal


def radial_frame(az_deg, z, r_surface, extra=0.0):
    az = radians(az_deg)
    radial = Vector((sin(az), -cos(az), 0.0))
    x_axis = Vector((cos(az), sin(az), 0.0))
    up = Vector((0.0, 0.0, 1.0))
    center = radial * (r_surface + extra) + Vector((0.0, 0.0, z))
    return frame_at(center, x_axis, up, radial), center, x_axis, up, radial


def make_cone_shell():
    # Structural ceramic backshell: flank -> rounded shoulder -> cylindrical forward bay.
    flank_z = [-0.948, -0.80, -0.64, -0.48, -0.32, -0.16, 0.0, 0.14, 0.28, 0.42, 0.54, 0.62, Z_SHOULDER]
    shoulder_z = [0.660, 0.675, 0.690, 0.705, 0.720, 0.735, 0.750, 0.765, 0.778, Z_BAY]
    bay_z = [0.800, 0.840, 0.880, 0.920, 0.960, 0.990, 1.010, Z_BAY_TOP]
    outer = [(cone_r(z), z) for z in flank_z]
    outer += [(cone_r(z), z) for z in shoulder_z]
    outer += [(R_BAY, z) for z in bay_z]
    outer += [(R_BAY - 0.008, 1.024)]
    inner = [(R_BAY - 0.050, 1.020), (R_BAY - 0.050, Z_BAY)]
    inner += [(cone_r(z) - 0.050, z) for z in reversed(shoulder_z)]
    inner += [(cone_r(z) - 0.050, z) for z in reversed(flank_z)]
    inner += [(cone_r(Z_CONE_BOT) - 0.045, Z_CONE_BOT)]
    lathe('Backshell structure', outer + inner, CERAMIC, n=112, sharp=0.55)

    # Circumferential panel seam rings on the curved flank.
    for zc in (-0.42, 0.30):
        top_r = cone_r(zc + 0.012) + 0.004
        bot_r = cone_r(zc - 0.012) + 0.004
        prof = [(cone_r(zc - 0.012) - 0.010, zc - 0.012), (bot_r, zc - 0.012),
                (top_r, zc + 0.012), (cone_r(zc + 0.012) - 0.010, zc + 0.012)]
        lathe(f'Flank seam ring z={zc:+.2f}', prof, ANOD, n=112, sharp=0.36)

    # Longitudinal flank seams: segmented rods following the curved surface.
    seam_z = [-0.90, -0.74, -0.58, -0.42, -0.26, -0.10, 0.06, 0.22, 0.36, 0.50, 0.62]
    for i, a in enumerate(angles(16, radians(11.25))):
        for k, (z0, z1) in enumerate(zip(seam_z, seam_z[1:])):
            rod(f'Flank seam {i + 1:02d}.{k + 1}', point(a, cone_r(z0) + 0.0015, z0),
                point(a, cone_r(z1) + 0.0015, z1), 0.0042, ANOD, n=8, chamfer=0.0012)

    # Forward bay longitudinal seams (12) and two circumferential seams.
    for i, a in enumerate(angles(12, radians(15.0))):
        rod(f'Bay vertical seam {i + 1:02d}', point(a, R_BAY + 0.0015, 0.835),
            point(a, R_BAY + 0.0015, 1.005), 0.0040, ANOD, n=8, chamfer=0.0010)
    for zc in (0.845, 0.975):
        lathe(f'Bay seam ring z={zc:.3f}', [(R_BAY - 0.010, zc - 0.012), (R_BAY + 0.004, zc - 0.006),
                                             (R_BAY + 0.004, zc + 0.006), (R_BAY - 0.010, zc + 0.012)],
              ANOD, n=112, sharp=0.36)

    # Forward bay base trim ring with radial bolt circle.
    lathe('Forward bay base ring',
          [(0.560, 0.782), (0.630, 0.782), (0.652, 0.796), (0.652, 0.822), (0.632, 0.838), (0.560, 0.838)],
          TITAN, n=96, sharp=0.38)
    for i, a in enumerate(angles(20, radians(9.0))):
        radial_hex(f'Forward bay base bolt {i + 1:02d}', a, 0.652, 0.809, 0.010, 0.007, DARK)

    # Forward bay outer cylinder wall.
    lathe('Forward bay shell',
          [(0.550, 0.785), (R_BAY, 0.787), (R_BAY, Z_BAY_TOP), (0.550, Z_BAY_TOP)],
          CERAMIC, n=96, sharp=0.44)
    lathe('Forward bay top seam', [(R_BAY - 0.004, 0.992), (R_BAY + 0.004, 0.995),
                                    (R_BAY + 0.004, 1.001), (R_BAY - 0.004, 1.004)], ANOD, n=96, sharp=0.32)


def make_heat_shield():
    # Spherical-cap ablator, vertex exactly at z=-1.30 and rim radius 1.248.
    r_rim = 1.248
    z_rim = -0.984
    sag = (BOT_Z * -1.0) + z_rim  # vertical rise from vertex to rim = 0.316
    R_sph = (r_rim * r_rim + sag * sag) / (2.0 * sag)

    def z_front(r):
        return BOT_Z + R_sph - sqrt(max(0.0, R_sph * R_sph - r * r))

    radii = [0.0, 0.16, 0.34, 0.52, 0.70, 0.86, 1.00, 1.11, 1.19, 1.238]
    front = [(r, z_front(r)) for r in radii]
    z_rim_f = z_front(1.238)
    profile = front + [
        (r_rim, z_rim),
        (r_rim, z_rim + 0.026),
        (1.216, z_rim + 0.034),
        (0.98, z_rim + 0.086),
        (0.72, z_rim + 0.165),
        (0.40, z_rim + 0.235),
        (0.0, z_rim + 0.270),
    ]
    lathe('Ablative heat shield', profile, ABLATOR, n=112, sharp=0.70)

    # Thin dark sensor plugs embedded near the rim (symmetric, 8 off).
    for i, a in enumerate(angles(8, radians(22.5))):
        rr = 1.055
        zz = z_front(rr) + 0.001
        p = Vector(point(a, rr, zz))
        az = a
        x_axis = Vector((cos(az), sin(az), 0.0))
        z_axis = Vector((sin(az) * (rr / R_sph), -cos(az) * (rr / R_sph), -sqrt(max(0.0, 1.0 - (rr / R_sph) ** 2)))).normalized()
        y_axis = z_axis.cross(x_axis)
        F = frame_at(p, x_axis, y_axis, z_axis)
        plug = lathe(f'Heat shield sensor plug {i + 1:02d}', disc_profile(0.019, 0.012, 0.003), STEEL, n=14)
        place(plug, F, dz=0.003)
        inner = lathe(f'Heat shield sensor core {i + 1:02d}', disc_profile(0.010, 0.014, 0.002), ANOD, n=12)
        place(inner, F, dz=0.006)

    # Base separation ring and fasteners.
    lathe('Base separation ring',
          [(1.115, -1.000), (1.226, -1.000), (1.242, -0.986), (1.242, -0.966),
           (1.226, -0.952), (1.115, -0.952)], AL, n=112, sharp=0.38)
    for i, a in enumerate(angles(32, radians(5.625))):
        axial_bolt(f'Base ring bolt {i + 1:02d}', a, 1.219, -0.952, sign=+1, rad=0.0125, h=0.011, mat=STEEL)

    # Eight clamp lugs bridging the heat shield rim and base ring.
    for i, a in enumerate(angles(8, 0.0)):
        o = rounded_rect_prism(f'Rim clamp lug {i + 1:02d}', 0.052, 0.052, 0.038, 0.012, TITAN, bevel=0.006)
        o.matrix_world = Matrix.Translation((0.0, 0.0, 0.0))
        # orient: local x = tangent, local y = axial, local z = radial outward
        az = a
        loc = Vector(point(az, 1.220, -0.975))
        x_axis = Vector((cos(az), sin(az), 0.0))
        y_axis = Vector((0.0, 0.0, 1.0))
        z_axis = Vector((sin(az), -cos(az), 0.0))
        o.matrix_world = frame_at(loc, x_axis, y_axis, z_axis)
        hex_disc = lathe(f'Rim clamp lug screw {i + 1:02d}', disc_profile(0.009, 0.008, 0.002), STEEL, n=6, smooth=False)
        place(hex_disc, o.matrix_world, dz=0.022)


# ----------------------------------------------------------------------------
# Windows, hatch, docking assembly
# ----------------------------------------------------------------------------
def add_window(name, az, z, w, h):
    F, center, x, y, n = cone_frame(az, z)
    rr = min(w, h) * 0.27
    fr = rounded_rect_prism(name + ' frame', w + 0.10, h + 0.10, 0.072, rr + 0.030, TITAN, bevel=0.010)
    place(fr, F, dz=0.000)
    seal = rounded_rect_prism(name + ' seal', w + 0.036, h + 0.036, 0.094, rr + 0.012, DARK, bevel=0.007)
    place(seal, F, dz=0.010)
    glass = rounded_rect_prism(name + ' glass', w, h, 0.030, rr, GLASS, bevel=0.006)
    place(glass, F, dz=0.038)
    # Four small flush fasteners on the frame corners.
    for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
        bx = sx * (w / 2 + 0.020)
        by = sy * (h / 2 + 0.020)
        bolt = lathe(f'{name} frame bolt {k + 1}', disc_profile(0.0095, 0.010, 0.002), STEEL, n=6, smooth=False)
        place(bolt, F, dx=bx, dy=by, dz=0.043)


WINDOW_Z = -0.080
WINDOW_W = 0.29
WINDOW_H = 0.32


def add_windows():
    # Four identical windows: mirror-symmetric about both the front/back and left/right planes.
    add_window('Forward window left', -45.0, WINDOW_Z, WINDOW_W, WINDOW_H)
    add_window('Forward window right', 45.0, WINDOW_Z, WINDOW_W, WINDOW_H)
    add_window('Aft window left', -135.0, WINDOW_Z, WINDOW_W, WINDOW_H)
    add_window('Aft window right', 135.0, WINDOW_Z, WINDOW_W, WINDOW_H)


def add_hatch():
    # Sunk into the curved flank so the wide bezel seats on all edges.
    F, center, x, y, n = cone_frame(90.0, -0.28, extra=-0.010)
    # Bezel and hatch plug.
    bezel = rounded_rect_prism('Hatch bezel', 0.52, 0.62, 0.075, 0.115, TITAN, bevel=0.012, bevel_seg=3)
    place(bezel, F)
    plug = rounded_rect_prism('Hatch plug', 0.43, 0.53, 0.092, 0.085, CERAMIC, bevel=0.012, bevel_seg=3)
    place(plug, F, dz=0.036)  # outer face at local z=0.082
    # Hatch window (upper part of hatch plug).
    win_rr = 0.040
    wf = rounded_rect_prism('Hatch window frame', 0.235, 0.285, 0.034, 0.060, AL, bevel=0.008)
    place(wf, F, dx=-0.035, dy=0.060, dz=0.096)  # outer face 0.113
    ws = rounded_rect_prism('Hatch window seal', 0.190, 0.240, 0.040, 0.048, DARK, bevel=0.006)
    place(ws, F, dx=-0.035, dy=0.060, dz=0.103)  # outer face 0.123
    wg = rounded_rect_prism('Hatch window glass', 0.156, 0.206, 0.020, win_rr, GLASS, bevel=0.005)
    place(wg, F, dx=-0.035, dy=0.060, dz=0.113)  # outer face 0.123
    # Window frame fasteners.
    for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
        bolt = lathe(f'Hatch window bolt {k + 1}', disc_profile(0.0085, 0.010, 0.002), STEEL, n=6, smooth=False)
        place(bolt, F, dx=-0.035 + sx * 0.097, dy=0.060 + sy * 0.122, dz=0.096 + 0.017)

    # Two hinge blocks + hinge pins on the left (inboard) edge.
    for k, dy in enumerate((-0.150, 0.150)):
        hb = rounded_rect_prism(f'Hatch hinge block {k + 1}', 0.070, 0.135, 0.062, 0.025, TITAN, bevel=0.008)
        place(hb, F, dx=-0.247, dy=dy, dz=0.020)
        pin = lathe(f'Hatch hinge pin {k + 1}', disc_profile(0.0145, 0.148, 0.003), STEEL, n=18)
        place(pin, F @ Matrix.Translation((-0.270, dy, 0.036)) @ Matrix.Rotation(-pi / 2, 4, 'X'))
    # Latch handle assembly on the right edge.
    base = rounded_rect_prism('Hatch latch base', 0.060, 0.225, 0.032, 0.022, ANOD, bevel=0.008)
    place(base, F, dx=0.158, dy=0.000, dz=0.096)
    lever = rounded_rect_prism('Hatch latch lever', 0.032, 0.160, 0.038, 0.014, AMBER, bevel=0.008)
    place(lever, F, dx=0.166, dy=-0.010, dz=0.126)
    pivot = lathe('Hatch latch pivot', disc_profile(0.022, 0.022, 0.004), STEEL, n=20)
    place(pivot, F @ Matrix.Translation((0.158, -0.078, 0.118)))
    red_flag = rounded_rect_prism('Hatch release flag', 0.032, 0.040, 0.028, 0.008, RED, bevel=0.005)
    place(red_flag, F, dx=0.158, dy=0.083, dz=0.120)
    # Two latch keepers on the right side of the bezel.
    for k, dy in enumerate((-0.205, 0.205)):
        keep = rounded_rect_prism(f'Hatch latch keeper {k + 1}', 0.070, 0.058, 0.050, 0.020, TITAN, bevel=0.008)
        place(keep, F, dx=0.236, dy=dy, dz=0.024)
        kb = lathe(f'Hatch keeper bolt {k + 1}', disc_profile(0.010, 0.010, 0.002), STEEL, n=6, smooth=False)
        place(kb, F, dx=0.236, dy=dy, dz=0.051)
    # Stencil on the hatch plug below the window.
    local_text('HATCH', F, -0.035, -0.190, 0.0835, 0.030, WHITE)
    local_text('MB-03', F, 0.158, -0.090, 0.0975, 0.019, WHITE, extrude=0.0006)


def add_docking_assembly():
    # Docking collar sized for the 0.62 m-radius forward bay.
    collar = [
        (0.430, 1.005), (0.668, 1.005), (0.690, 1.020), (0.690, 1.102),
        (0.666, 1.125), (0.500, 1.125), (0.478, 1.108), (0.455, 1.056), (0.430, 1.038),
    ]
    lathe('Docking collar', collar, TITAN, n=96, sharp=0.38)
    for i, a in enumerate(angles(20, radians(9.0))):
        radial_hex(f'Docking collar side bolt {i + 1:02d}', a, 0.690, 1.055, 0.011, 0.007, DARK)
    for i, a in enumerate(angles(18, radians(10.0))):
        axial_bolt(f'Docking collar top bolt {i + 1:02d}', a, 0.586, 1.125, sign=+1, rad=0.011, h=0.008, mat=STEEL)

    # Forward hatch plug and seal/clamp rings.
    lathe('Forward hatch plug',
          [(0.0, 0.985), (0.435, 0.985), (0.435, 1.060), (0.420, 1.105), (0.0, 1.105)],
          AL, n=96, sharp=0.40)
    lathe('Forward hatch seal ring',
          [(0.290, 1.104), (0.345, 1.104), (0.352, 1.110), (0.352, 1.118), (0.290, 1.118)],
          DARK, n=72, sharp=0.34)
    lathe('Forward hatch clamp ring',
          [(0.190, 1.104), (0.288, 1.104), (0.296, 1.111), (0.296, 1.118), (0.190, 1.118)],
          AL, n=72, sharp=0.36)
    for i, a in enumerate(angles(16, radians(11.25))):
        axial_bolt(f'Forward hatch bolt {i + 1:02d}', a, 0.240, 1.118, sign=+1, rad=0.010, h=0.008, mat=STEEL)

    # Central docking mechanism / hatch actuator, top vertex exactly z=+1.300.
    mech = [
        (0.0, 1.100), (0.200, 1.100), (0.212, 1.112), (0.212, 1.134), (0.176, 1.152),
        (0.160, 1.176), (0.160, 1.198), (0.130, 1.216), (0.098, 1.238),
        (0.085, 1.256), (0.085, 1.272), (0.060, 1.288), (0.0, 1.300),
    ]
    lathe('Docking hatch mechanism', mech, STEEL, n=64, sharp=0.42)
    for i, a in enumerate(angles(3, radians(30.0))):
        b = lathe(f'Docking hatch latch {i + 1}', disc_profile(0.024, 0.016, 0.005), ANOD, n=18)
        b.location = point(a, 0.074, 1.266)
        b.rotation_euler = (0, 0, a)

    # Three docking guide petals on the collar, at 0/120/240 deg.
    for i, az in enumerate((0.0, 120.0, 240.0), start=1):
        a = radians(az)
        x_axis = Vector((cos(a), sin(a), 0.0))
        petal = rounded_rect_prism(f'Docking guide petal {i}', 0.105, 0.130, 0.028, 0.018, TITAN, bevel=0.008)
        loc = Vector(point(a, 0.704, 1.100))
        petal.matrix_world = frame_at(loc, x_axis, Vector((0.0, 0.0, 1.0)), Vector((sin(a), -cos(a), 0.0)))
        hook = rounded_rect_prism(f'Docking guide petal {i} hook', 0.085, 0.030, 0.046, 0.010, TITAN, bevel=0.006)
        hloc = Vector(point(a, 0.672, 1.148))
        inward = x_axis.cross(Vector((0, 0, 1))) * -1.0
        hook.matrix_world = frame_at(hloc, x_axis, inward, Vector((0, 0, 1)))
        mark = rounded_rect_prism(f'Docking petal {i} mark', 0.030, 0.020, 0.006, 0.004, AMBER, bevel=0.001)
        mmoloc = Vector(point(a, 0.720, 1.100))
        mark.matrix_world = frame_at(mmoloc, x_axis, Vector((0.0, 0.0, 1.0)), Vector((sin(a), -cos(a), 0.0)))

    # Three latch drive blocks on the collar top face.
    for i, az in enumerate((60.0, 180.0, 300.0), start=1):
        a = radians(az)
        x_axis = Vector((cos(a), sin(a), 0.0))
        inward = Vector((-sin(a), cos(a), 0.0))
        loc = Vector(point(a, 0.568, 1.125))
        Fd = frame_at(loc, x_axis, inward, Vector((0.0, 0.0, 1.0)))
        block = rounded_rect_prism(f'Docking drive block {i}', 0.068, 0.055, 0.050, 0.015, ANOD, bevel=0.007)
        place(block, Fd, dy=0.004, dz=0.025)
        bolt = lathe(f'Docking drive block bolt {i}', disc_profile(0.011, 0.008, 0.002), STEEL, n=6, smooth=False)
        place(bolt, Fd, dy=0.004, dz=0.054)

    # Rendezvous target plate on the upper flank between the windows and shoulder.
    target = rounded_rect_prism('Docking target plate', 0.080, 0.045, 0.012, 0.006, DARK, bevel=0.002)
    F, center, x, y, n = cone_frame(0.0, 0.440, extra=-0.002)
    place(target, F, dz=0.0)
    local_text('TGT', F, 0.0, 0.0, 0.0065, 0.019, WHITE, extrude=0.0005)


def add_data_plates():
    # Lower flank serial plate.
    F, center, x, y, n = cone_frame(0.0, -0.55, extra=0.003)
    plate = rounded_rect_prism('Lower flank data plate', 0.260, 0.066, 0.024, 0.014, ANOD, bevel=0.004)
    place(plate, F, dz=0.000)
    local_text('MB  S/N 0003', F, 0.0, 0.0, 0.0135, 0.029, WHITE, extrude=0.0007)
    for k, sx in enumerate((-1, 1)):
        bolt = lathe(f'Lower data plate rivet {k + 1}', disc_profile(0.0065, 0.008, 0.002), STEEL, n=10, smooth=False)
        place(bolt, F, dx=sx * 0.118, dy=0.0, dz=0.014)

    # Forward bay nameplate, radial on the cylindrical bay at x=0 (front).
    F2, center, x, y, n = radial_frame(0.0, 0.910, R_BAY, extra=0.004)
    nameplate = rounded_rect_prism('Forward bay nameplate', 0.270, 0.068, 0.026, 0.015, ANOD, bevel=0.004)
    place(nameplate, F2, dz=0.0)
    local_text('MK2 CAPSULE', F2, 0.0, 0.0, 0.0140, 0.028, WHITE, extrude=0.0007)
    for k, sx in enumerate((-1, 1)):
        bolt = lathe(f'Bay nameplate rivet {k + 1}', disc_profile(0.0065, 0.008, 0.002), STEEL, n=10, smooth=False)
        place(bolt, F2, dx=sx * 0.122, dy=0.0, dz=0.015)

    # Rescue marker beside the hatch.
    Fh, *_ = cone_frame(90.0, 0.150, extra=-0.002)
    marker = rounded_rect_prism('Rescue marker plate', 0.095, 0.125, 0.018, 0.010, RED, bevel=0.002)
    place(marker, Fh)
    local_text('RESCUE', Fh, 0.0, 0.0, 0.0105, 0.0185, WHITE, extrude=0.0005)


def build_all():
    make_cone_shell()
    make_heat_shield()
    add_windows()
    add_hatch()
    add_docking_assembly()
    add_data_plates()


# ----------------------------------------------------------------------------
# Bake, validate bounds, export
# ----------------------------------------------------------------------------
edit = b.data.collections.new('EDIT  pod_mk2')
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
merged['crew_capacity'] = 3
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
    'designation': 'MB-X3-CMD-CAPSULE-MK2-A',
    'variant': 'MK2',
    'archetype': 'conical 3-crew capsule (Apollo/Orion-class proportion, original engineering reconstruction)',
    'asset_glb': PART_ID + '.glb',
    'units': 'metres',
    'axes': {'up': '+Z', 'forward': '-Y', 'heat_shield': '-Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'top_node_m': [0.0, 0.0, TOP_Z],
    'bottom_node_m': [0.0, 0.0, BOT_Z],
    'crew_capacity': 3,
    'heat_shield': {'vertex_z_m': BOT_Z, 'rim_radius_m': 1.248, 'rim_z_m': -0.984, 'material': 'Ablator'},
    'separation_ring': {'z_m': [-1.000, -0.952], 'outer_radius_m': 1.242, 'bolts': 32, 'clamp_lugs': 8},
    'windows': [
        {'key': 'forward_left', 'azimuth_deg': -45.0, 'z_m': WINDOW_Z, 'size_m': [WINDOW_W, WINDOW_H]},
        {'key': 'forward_right', 'azimuth_deg': 45.0, 'z_m': WINDOW_Z, 'size_m': [WINDOW_W, WINDOW_H]},
        {'key': 'aft_left', 'azimuth_deg': -135.0, 'z_m': WINDOW_Z, 'size_m': [WINDOW_W, WINDOW_H]},
        {'key': 'aft_right', 'azimuth_deg': 135.0, 'z_m': WINDOW_Z, 'size_m': [WINDOW_W, WINDOW_H]},
    ],
    'window_layout': {'symmetry': 'four identical windows, mirror-symmetric about front/back and left/right planes',
                      'azimuth_deg': [-135.0, -45.0, 45.0, 135.0], 'z_m': WINDOW_Z,
                      'size_m': [WINDOW_W, WINDOW_H]},
    'hatch': {'azimuth_deg': 90.0, 'z_m': -0.28, 'type': 'side hatch with window', 'hinge': 'inboard edge', 'state': 'closed'},
    'cone_profile': {
        'type': 'blunt conical flank with wide rounded shoulder and cylindrical forward bay (Apollo/Orion-class proportions)',
        'base_radius_m': R_BASE, 'base_z_m': Z_CONE_BOT,
        'shoulder_radius_m': R_SHOULDER, 'shoulder_z_m': Z_SHOULDER,
        'bay_radius_m': R_BAY, 'bay_z_m': [Z_BAY, Z_BAY_TOP],
        'shape_exponent': SHOULDER_P,
    },
    'forward_bay': {'outer_radius_m': R_BAY, 'z_m': [Z_BAY, Z_BAY_TOP]},
    'docking_system': {'collar_outer_radius_m': 0.690, 'collar_z_m': [1.005, 1.125], 'petals': 3,
                       'hatch_mechanism_top_z_m': TOP_Z, 'type': 'low-profile docking collar with central hatch actuator'},
    'main_components': [
        {'key': 'ablative_heat_shield', 'description': 'Spherical-cap ablator, vertex z=-1.300, rim radius 1.248, 8 sensor plugs'},
        {'key': 'base_separation_ring', 'description': 'Al-Li base ring, 32 bolts, 8 rim clamp lugs'},
        {'key': 'backshell', 'description': 'Ceramic-white blunt flank + wide rounded shoulder + cylindrical forward bay, panel seams'},
        {'key': 'windows', 'description': '4 identical framed sapphire windows at -135/-45/45/135 deg on the curved flank'},
        {'key': 'side_hatch', 'description': 'Right-side hatch with window, 2 hinges, latch lever and red release flag'},
        {'key': 'forward_bay_and_docking', 'description': 'Cylindrical forward bay, docking collar (0.69 m radius), 3 guide petals, forward hatch and central actuator'},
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


area_light('Key softbox', (-3.6, -5.4, 4.8), 950, 4.5, (1.0, 0.90, 0.78))
area_light('Cool rim', (4.2, 2.8, 3.8), 1200, 4.0, (0.62, 0.78, 1.0))
area_light('Front fill', (1.8, -5.8, 0.8), 380, 3.6, (0.86, 0.91, 1.0))
area_light('Low kicker', (-4.0, -2.5, -1.8), 330, 3.2, (0.80, 0.87, 1.0))
area_light('Top/forward', (0.6, -0.8, 5.2), 300, 2.6, (1.0, 0.93, 0.82), target=(0.0, 0.0, 0.8))
area_light('Heat shield fill', (2.8, -4.0, -2.6), 680, 3.5, (0.96, 0.90, 0.82), target=(0.0, 0.0, -0.7))

floor_mesh = b.data.meshes.new('Studio floor')
floor_mesh.from_pydata([(-24, -24, 0), (24, -24, 0), (24, 24, 0), (-24, 24, 0)], [], [(0, 1, 2, 3)])
floor_mat = material('Studio.Floor', (0.014, 0.019, 0.027), 0.0, 0.84)
floor_mesh.materials.append(floor_mat)
floor = studio_obj('Studio floor', floor_mesh, (0, 0, -1.301))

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


pose((3.25, -5.65, 2.25), (0.0, 0.0, 0.02), 62.0, 1500, 1350)
render('pod_mk2')
pose((1.30, -3.35, 0.58), (0.15, -0.35, 0.05), 62.0, 1400, 1250)
render('pod_mk2_front')
pose((0.35, -0.55, 5.60), (0.0, 0.0, 0.15), 62.0, 1350, 1350)
render('pod_mk2_top')
pose((3.55, 4.55, 2.35), (0.0, 0.0, 0.05), 60.0, 1300, 1200)
floor.hide_render = True
render('pod_mk2_rear')
pose((2.65, -4.15, -2.95), (0.0, 0.0, -0.55), 62.0, 1300, 1150)
render('pod_mk2_heat')

b.context.preferences.filepaths.save_version = 0
b.ops.wm.save_as_mainfile(filepath=str(out / 'pod_mk2.blend'), compress=True)
print('DONE', out, flush=True)
