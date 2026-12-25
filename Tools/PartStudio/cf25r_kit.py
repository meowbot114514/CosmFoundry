"""Shared geometry / material / export helpers for CF25R realistic hardware staging scripts.

The helper conventions match the existing build_*_real.py scripts (Blender 5.2 LTS):
  - +Z up, metres, origin at part centre (or centred by the script before export)
  - editable objects live in an `EDIT  <part_id>` collection, baked/joined into one mesh
  - GLB exported at real metric scale, FBX exported unit-cube mapped for MeshScaleM = (W, D, H)
"""
import bpy as b
import bmesh
import json
import math
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt, atan2
from mathutils import Vector, Matrix

group = None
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


def init_materials():
    material('MB.AlLithium2195', (0.56, 0.57, 0.56), 0, 0.82)
    material('MB.AlAnodized7075', (0.11, 0.135, 0.17), 0.05, 0.74)
    material('MB.Steel17-7', (0.62, 0.64, 0.67), 0.7, 0.65)
    material('MB.Inconel718', (0.33, 0.27, 0.2), 0.75, 0.62)
    material('MB.Titanium6Al4V', (0.36, 0.38, 0.41), 0.25, 0.76)
    material('MB.Gunmetal', (0.1, 0.105, 0.115), 0.05, 0.78)
    material('MB.Carbon', (0.018, 0.018, 0.02), 0, 0.76)
    material('MB.AmberAnodized', (0.78, 0.34, 0.025), 0.05, 0.68)
    material('MB.SafetyRed', (0.58, 0.035, 0.022), 0, 0.6)
    material('MB.MarkingWhite', (0.82, 0.8, 0.72), 0, 0.64)
    material('MB.CopperBraid', (0.52, 0.26, 0.1), 0.45, 0.66)
    material('MB.Brass', (0.62, 0.44, 0.16), 0.75, 0.55)
    material('MB.HeatTintedInconel', (0.16, 0.105, 0.065), 0.35, 0.72)
    material('MB.CopperAlloy', (0.42, 0.205, 0.08), 0.75, 0.58)
    material('MB.GoldMLI', (0.46, 0.275, 0.06), 0.8, 0.56)
    material('MB.CarbonCarbon', (0.02, 0.02, 0.023), 0, 0.72)
    material('MB.CeramicWhite', (0.585, 0.57, 0.525), 0, 0.66)
    material('MB.Ablator', (0.055, 0.044, 0.036), 0, 0.92)
    material('MB.SapphireGlass', (0.018, 0.052, 0.095), 0, 0.1)
    material('MB.CryoInsulation', (0.61, 0.585, 0.525), 0, 0.84)
    return materials


def init_scene(world_name='CF25R World', exposure=-1.35):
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
    scene.view_settings.exposure = exposure
    scene.world = b.data.worlds.new(world_name)
    scene.world.use_nodes = True
    scene.world.node_tree.nodes['Background'].inputs[0].default_value = (0.022, 0.028, 0.040, 1.0)
    scene.world.node_tree.nodes['Background'].inputs[1].default_value = 0.55
    return scene


def start_group(name):
    global group
    coll = b.data.collections.new('EDIT  ' + name)
    b.context.scene.collection.children.link(coll)
    group = coll
    return coll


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


def lathe_at(name, profile, mat, matrix, n=64, sharp=0.48):
    """Lathe around local Z, then place with a world matrix."""
    o = lathe(name, profile, mat, n=n, sharp=sharp)
    o.matrix_world = matrix
    return o


def lathe_arc(name, profile, a0, a1, nseg, mat, sharp=0.48):
    """Open arc shell (profile r,z revolved from a0..a1)."""
    v = []
    f = []
    for i in range(nseg + 1):
        a = a0 + (a1 - a0) * i / nseg
        v.extend(point(a, r, z) for r, z in profile)
    m = len(profile)
    for i in range(nseg):
        b0 = i * m
        b1 = (i + 1) * m
        for j in range(m):
            k = (j + 1) % m
            f.append((b0 + j, b0 + k, b1 + k, b1 + j))
    f.append(tuple(range(m - 1, -1, -1)))
    f.append(tuple(nseg * m + j for j in range(m)))
    return mesh_obj(name, v, f, mat, smooth=True, sharp=sharp)


def arc_solid(name, profile, a0, a1, nseg, mat):
    """Closed solid arc body: profile is a closed (r,z) loop."""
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


def disc_profile(rad, depth, chamfer=0.0025):
    c = min(chamfer, depth * 0.25, rad * 0.2)
    return [(0.0, -depth / 2), (rad - c, -depth / 2), (rad, -depth / 2 + c),
            (rad, depth / 2 - c), (rad - c, depth / 2), (0.0, depth / 2)]


def ring_profile(r_in, r_out, z0, z1, chamfer=0.004):
    c = min(chamfer, (z1 - z0) * 0.25, (r_out - r_in) * 0.25)
    return [(r_in, z0), (r_out - c, z0), (r_out, z0 + c), (r_out, z1 - c),
            (r_out - c, z1), (r_in, z1)]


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


def box_at(name, a, r, z, w, depth, h, mat, bevel=0.007, segments=2, dx=0.0, dz=0.0):
    v = [(x * w / 2, y * depth / 2, t * h / 2) for t in (-1, 1) for x, y in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
    f = [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i) for i in range(4)]
    loc = Vector(point(a, r, z)) + tangent(a) * dx + Vector((0, 0, dz))
    o = mesh_obj(name, v, f, mat, loc=loc, rot=(0, 0, a), smooth=False)
    _bevel(o, bevel, w, depth, h, segments)
    return o


def _bevel(o, bevel, w, d, h, segments=2):
    if bevel > 0:
        md = o.modifiers.new('Machined edges', 'BEVEL')
        md.width = min(bevel, w * 0.35, d * 0.35, h * 0.35)
        md.segments = segments


def box_centered(name, w, d, h, mat, bevel=0.006, segments=2):
    v = [(x * w / 2, y * d / 2, t * h / 2) for t in (-1, 1) for x, y in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
    f = [(3, 2, 1, 0), (4, 5, 6, 7)] + [(i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i) for i in range(4)]
    o = mesh_obj(name, v, f, mat, loc=(0, 0, 0), smooth=False)
    _bevel(o, bevel, w, d, h, segments)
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


def radial_pos(a, r, z, dx=0.0, dz=0.0):
    return Vector(point(a, r, z)) + tangent(a) * dx + Vector((0.0, 0.0, dz))


def radial_disc(name, a, r_face, z, rad, depth, mat, n=20, dx=0.0, dz=0.0):
    loc = radial_pos(a, r_face + depth / 2, z, dx, dz)
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=loc, rot=(pi / 2, 0, a))


def radial_hex(name, a, r_face, z, rad, depth, mat, dx=0.0, dz=0.0):
    loc = radial_pos(a, r_face + depth / 2, z, dx, dz)
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=loc, rot=(pi / 2, 0, a), smooth=False)


def axial_disc(name, a, r, z, rad, depth, mat, n=20):
    return lathe(name, disc_profile(rad, depth), mat, n=n, loc=point(a, r, z))


def axial_hex(name, a, r, z, rad, depth, mat):
    prof = [(0.0, -depth / 2), (rad, -depth / 2), (rad, depth / 2), (0.0, depth / 2)]
    return lathe(name, prof, mat, n=6, loc=point(a, r, z), smooth=False)


def axial_bolt(name, a, r, z_base, sign=1, rad=0.024, h=0.014, mat=None, washer_mat=None):
    mat = mat or materials['MB.Steel17-7']
    washer_mat = washer_mat or materials['MB.Gunmetal']
    lathe(name + ' washer', disc_profile(rad * 1.22, 0.004, 0.001), washer_mat, n=16,
          loc=point(a, r, z_base + sign * 0.002))
    prof = [(0.0, -h / 2), (rad, -h / 2), (rad, h / 2), (0.0, h / 2)]
    lathe(name, prof, mat, n=6, loc=point(a, r, z_base + sign * (0.004 + h / 2)), smooth=False)


def collar_ring(name, az_deg, r_center, z, r_in, r_out, h, mat):
    return lathe(name, [(r_in, z - h / 2), (r_out, z - h / 2 + 0.004), (r_out, z + h / 2 - 0.004), (r_in, z + h / 2)],
                 mat, n=28, loc=(sin(radians(az_deg)) * r_center, -cos(radians(az_deg)) * r_center, 0.0), sharp=0.36)


def bolt_circle_z(name, count, r, z, sign=1, rad=0.016, h=0.012, mat=None, start_deg=0.0):
    for i, a in enumerate(angles(count, radians(start_deg))):
        axial_bolt(f'{name} {i + 1:02d}', a, r, z, sign=sign, rad=rad, h=h, mat=mat)


def curve_pipe_local(name, pts, radius, mat, res=1):
    return pipe(name, pts, radius, mat, res=res)


# ---------------------------------------------------------------------------
# Bake / export / studio helpers
# ---------------------------------------------------------------------------
def bake_group(part_id, W, D, H, center_origin=False, assert_bounds=True):
    scene = b.context.scene
    deps = b.context.evaluated_depsgraph_get()
    # optional bbox centering (for assets authored around a pivot rather than the bbox centre)
    center = Vector((0, 0, 0))
    if center_origin:
        xs = []; ys = []; zs = []
        for obj in list(group.objects):
            if obj.type not in {'MESH', 'CURVE', 'FONT'}:
                continue
            ev = obj.evaluated_get(deps)
            me = b.data.meshes.new_from_object(ev, depsgraph=deps)
            me.transform(obj.matrix_world)
            for v in me.vertices:
                xs.append(v.co.x); ys.append(v.co.y); zs.append(v.co.z)
            b.data.meshes.remove(me)
        center = Vector(((min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2, (min(zs) + max(zs)) / 2))
    comp_count = len([o for o in group.objects if o.type in {'MESH', 'CURVE', 'FONT'}])
    copies = []
    for obj in list(group.objects):
        if obj.type not in {'MESH', 'CURVE', 'FONT'}:
            continue
        ev = obj.evaluated_get(deps)
        me = b.data.meshes.new_from_object(ev, depsgraph=deps)
        co = b.data.objects.new('Bake', me)
        scene.collection.objects.link(co)
        me.transform(Matrix.Translation(-center) @ obj.matrix_world)
        copies.append(co)
    b.ops.object.select_all(action='DESELECT')
    for co in copies:
        co.select_set(True)
    b.context.view_layer.objects.active = copies[0]
    b.ops.object.join()
    merged = copies[0]
    merged.name = part_id
    merged.data.name = part_id
    merged['part_id'] = part_id
    merged['height_m'] = H
    merged['diameter_m'] = W
    b.ops.object.mode_set(mode='EDIT')
    b.ops.mesh.select_all(action='SELECT')
    b.ops.uv.smart_project(angle_limit=radians(58.0), island_margin=0.002, scale_to_bounds=True)
    b.ops.object.mode_set(mode='OBJECT')
    b.context.view_layer.update()
    verts_w = [merged.matrix_world @ v.co for v in merged.data.vertices]
    min_z = min(v.z for v in verts_w); max_z = max(v.z for v in verts_w)
    max_r = max(sqrt(v.x * v.x + v.y * v.y) for v in verts_w)
    bounds = {
        'x': (min(v.x for v in verts_w), max(v.x for v in verts_w)),
        'y': (min(v.y for v in verts_w), max(v.y for v in verts_w)),
        'z': (min_z, max_z),
        'max_r': max_r,
    }
    if assert_bounds:
        assert abs((max_z - min_z) - H) < 0.002, (part_id, min_z, max_z, H)
    merged.data.calc_loop_triangles()
    tris = len(merged.data.loop_triangles)
    slots = [m.name for m in merged.data.materials]
    stats = {'components': comp_count, 'vertices': len(verts_w), 'triangles': tris,
             'slots': slots, 'min_z': round(min_z, 6), 'max_z': round(max_z, 6),
             'max_radius_m': round(max_r, 6), 'center_origin_shift': [round(c, 5) for c in center]}
    print('MERGED', part_id, json.dumps(stats, ensure_ascii=False), flush=True)
    group.hide_render = True
    group.hide_viewport = True
    return merged, verts_w, stats, bounds


def export_glb(merged, path):
    b.ops.object.select_all(action='DESELECT')
    merged.select_set(True)
    b.context.view_layer.objects.active = merged
    b.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True,
                            export_yup=True, export_extras=True, export_animations=False,
                            export_tangents=True)


def export_fbx_unit(merged, path, W, D, H):
    scale = Matrix.Diagonal((W, D, H, 1.0))
    merged.data.transform(scale.inverted())
    b.context.view_layer.update()
    b.ops.export_scene.fbx(filepath=str(path), use_selection=True, object_types={'MESH'},
                           apply_unit_scale=True, apply_scale_options='FBX_SCALE_UNITS',
                           axis_forward='-Y', axis_up='Z', mesh_smooth_type='FACE', bake_anim=False)
    merged.data.transform(scale)
    b.context.view_layer.update()


class Studio:
    def __init__(self, floor_z=-1.0, key=1400, lights_scale=1.0):
        self.scene = b.context.scene
        self.coll = b.data.collections.new('Studio')
        self.scene.collection.children.link(self.coll)
        self.floor_z = floor_z
        self._lights(lights_scale)
        fm = b.data.meshes.new('Studio floor')
        fm.from_pydata([(-40, -40, 0), (40, -40, 0), (40, 40, 0), (-40, 40, 0)], [], [(0, 1, 2, 3)])
        fmat = material('Studio.Floor', (0.013, 0.018, 0.026), 0.0, 0.86)
        fm.materials.append(fmat)
        self.floor = b.data.objects.new('Studio floor', fm)
        self.coll.objects.link(self.floor)
        self.floor.location = (0, 0, floor_z)
        cd = b.data.cameras.new('Studio camera')
        self.cam = b.data.objects.new('Studio camera', cd)
        self.coll.objects.link(self.cam)
        self.scene.camera = self.cam
        self.scene.render.resolution_percentage = 100
        self.scene.render.image_settings.file_format = 'PNG'
        self.scene.render.film_transparent = False
        self.scene.render.image_settings.color_mode = 'RGB'
        self.out = None

    def _area(self, name, xyz, power, size, color, target):
        ld = b.data.lights.new(name, 'AREA')
        ld.energy = power * self._ls
        ld.shape = 'DISK'
        ld.size = size
        ld.color = color
        o = b.data.objects.new(name, ld)
        self.coll.objects.link(o)
        o.location = xyz
        o.rotation_euler = (Vector(target) - o.location).to_track_quat('-Z', 'Y').to_euler()
        return o

    def _lights(self, lights_scale):
        self._ls = lights_scale
        self._area('Key softbox', (-4.5, -6.2, 5.6), 1400, 5.0, (1.0, 0.90, 0.78), (0, 0, 0.5))
        self._area('Cool rim', (4.8, 3.4, 4.2), 1650, 4.2, (0.62, 0.78, 1.0), (0, 0, 0.5))
        self._area('Front fill', (2.0, -6.8, 0.4), 520, 4.0, (0.86, 0.91, 1.0), (0, 0, 0))
        self._area('Low kicker', (-4.5, -3.0, -3.6), 520, 3.5, (0.80, 0.87, 1.0), (0, 0, -1.2))
        self._area('Top fill', (0.8, -1.0, 6.4), 520, 3.0, (1.0, 0.93, 0.82), (0, 0, 1.4))
        self._area('Rear fill', (-4.6, 8.2, 4.2), 900, 4.2, (0.92, 0.94, 1.0), (0, 0, 0.4))

    def render(self, out_dir, name, pos, target, lens, w, h, floor=True):
        self.floor.hide_render = not floor
        self.cam.location = pos
        self.cam.rotation_euler = (Vector(target) - self.cam.location).to_track_quat('-Z', 'Y').to_euler()
        self.cam.data.lens = lens
        self.scene.render.resolution_x = w
        self.scene.render.resolution_y = h
        self.scene.render.filepath = str(Path(out_dir) / (name + '.png'))
        b.ops.render.render(write_still=True)


def save_blend(out_dir, part_id):
    b.context.preferences.filepaths.save_version = 0
    b.ops.wm.save_as_mainfile(filepath=str(Path(out_dir) / (part_id + '.blend')), compress=True)


def write_json(path, data):
    Path(path).write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
