"""Build the game-ready F/A-18D assets from the supplied motion-study scene.

  blender --background --python Tools/PartStudio/build_fa18d.py -- \
      --source Art/CF25R/fa18d/FA18D_source.blend --out Art/CF25R/fa18d

Outputs
  fa18d_asset.blend, fa18d.glb, SM_fa18d.fbx, fa18d.png, mechanisms.json
  parts/SM_fa18d_p_<id>.fbx   one local-pivot mesh per animated group
  fa18d_articulation.json     rest hierarchy, channels and motion gains

Source frame: Blender art frame (X = span/right, Y = aft, Z = up, nose -Y).
Game part frame: X = up, Y = right span, Z = nose.  A source point maps to
part metres as (z - zc, x - xc, -(y - yc)).  Blender's FBX/GLB exporters hand
UE/glTF axes through as (X, -Y, Z), so meshes are authored in export coords
(px, -py, pz): UE then sees the numeric part frame, while GLB stays a valid
centred, unit-scaled catalogue asset.
"""
from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

import bpy
import bmesh
import numpy as np
from mathutils import Matrix, Quaternion, Vector

PALETTE = ['MB.AlLithium2195', 'MB.AlAnodized7075', 'MB.Gunmetal', 'MB.Titanium6Al4V',
           'MB.Carbon', 'MB.HeatTintedInconel', 'MB.SapphireGlass', 'MB.SafetyRed']
PAL_INDEX = {n: i for i, n in enumerate(PALETTE)}
PALETTE_RGB = {
    'MB.AlLithium2195': (0.56, 0.57, 0.56), 'MB.AlAnodized7075': (0.11, 0.135, 0.17),
    'MB.Gunmetal': (0.10, 0.105, 0.115), 'MB.Titanium6Al4V': (0.36, 0.38, 0.41),
    'MB.Carbon': (0.018, 0.018, 0.02), 'MB.HeatTintedInconel': (0.27, 0.19, 0.13),
    'MB.SapphireGlass': (0.12, 0.22, 0.30), 'MB.SafetyRed': (0.58, 0.035, 0.022),
}

# Logical motion channels consumed by the runtime (see CosmFA18DArticulation.h).
CHANNELS = ['AileronL', 'AileronR', 'FlapL', 'FlapR', 'Slat', 'StabilatorL', 'StabilatorR',
            'RudderL', 'RudderR', 'SpeedBrake', 'Retract', 'DoorMain', 'DoorNose',
            'PreDoorMain', 'PreDoorNose', 'Truck', 'Oleo', 'Steer', 'Canopy', 'Ladder',
            'Hook', 'WingFold', 'Nozzle', 'Rotor', 'WheelSpin', 'LaunchBarRetract']
CH_INDEX = {n: i for i, n in enumerate(CHANNELS)}

A3 = np.array([[0.0, 0.0, 1.0], [1.0, 0.0, 0.0], [0.0, -1.0, 0.0]])  # art vector -> part vector


def slug(name: str) -> str:
    return ''.join(c.lower() if c.isalnum() else '_' for c in name).strip('_')


def mat_to_quat(R: np.ndarray):
    """3x3 rotation matrix -> quaternion (x, y, z, w)."""
    m = R
    tr = m[0, 0] + m[1, 1] + m[2, 2]
    if tr > 0:
        S = math.sqrt(tr + 1.0) * 2
        w = 0.25 * S
        x = (m[2, 1] - m[1, 2]) / S
        y = (m[0, 2] - m[2, 0]) / S
        z = (m[1, 0] - m[0, 1]) / S
    elif m[0, 0] > m[1, 1] and m[0, 0] > m[2, 2]:
        S = math.sqrt(1.0 + m[0, 0] - m[1, 1] - m[2, 2]) * 2
        w = (m[2, 1] - m[1, 2]) / S
        x = 0.25 * S
        y = (m[0, 1] + m[1, 0]) / S
        z = (m[0, 2] + m[2, 0]) / S
    elif m[1, 1] > m[2, 2]:
        S = math.sqrt(1.0 + m[1, 1] - m[0, 0] - m[2, 2]) * 2
        w = (m[0, 2] - m[2, 0]) / S
        x = (m[0, 1] + m[1, 0]) / S
        y = 0.25 * S
        z = (m[1, 2] + m[2, 1]) / S
    else:
        S = math.sqrt(1.0 + m[2, 2] - m[0, 0] - m[1, 1]) * 2
        w = (m[1, 0] - m[0, 1]) / S
        x = (m[0, 2] + m[2, 0]) / S
        y = (m[1, 2] + m[2, 1]) / S
        z = 0.25 * S
    return np.array([x, y, z, w], float)


def quat_to_mat(q):
    x, y, z, w = q
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def rot_axis_angle(axis, deg):
    a = math.radians(deg)
    ax = np.asarray(axis, float)
    ax = ax / max(np.linalg.norm(ax), 1e-12)
    x, y, z = ax
    c, s = math.cos(a), math.sin(a)
    C = 1 - c
    return np.array([[c + x * x * C, x * y * C - z * s, x * z * C + y * s],
                     [y * x * C + z * s, c + y * y * C, y * z * C - x * s],
                     [z * x * C - y * s, z * y * C + x * s, c + z * z * C]])


def map_source_materials(mats):
    """Map any source M_D_* material to one of the eight MB palette slots."""
    out = {}
    for m in mats:
        n = m.name if m else ''
        col = tuple(float(c) for c in m.diffuse_color[:3]) if m else (0.3, 0.3, 0.3)
        short = n.replace('M_D_', '')
        target = None
        if short in ('Canopy', 'HUD', 'LensR', 'LensG', 'Lamp', 'Bar'):
            target = 'MB.SapphireGlass'
        elif short in ('Red', 'Caution', 'Return'):
            target = 'MB.SafetyRed'
        elif short in ('HotLiner', 'Soot', 'Bronze', 'Bushing', 'Shingle'):
            target = 'MB.HeatTintedInconel'
        elif short in ('Tyre', 'Rubber', 'Gasket', 'Cockpit', 'Cut', 'Void', 'Graphite',
                       'DuctDeep', 'Hose', 'Cable', 'Seal', 'Brake', 'FanSteel', 'Fabric'):
            target = 'MB.Carbon'
        elif short in ('Gunmetal', 'Slate', 'Recess', 'Join', 'Dull', 'Bar', 'Shade'):
            target = 'MB.Gunmetal'
        elif short in ('Gear', 'Pale', 'Bright', 'Primed', 'Strip', 'Chrome', 'Nickel', 'Well'):
            target = 'MB.AlLithium2195'
        elif short in ('Titanium', 'Steel', 'Clamp', 'Fitting', 'Alu', 'Lip', 'Duct'):
            target = 'MB.Titanium6Al4V'
        elif short in ('Airframe', 'Paint', 'Panel', 'Fair', 'Wing', 'Fore', 'Aft', 'Belly',
                       'Cloud', 'Grey', 'Patch', 'Lateral', 'Tail', 'Trim', 'Port', 'Insignia',
                       'Stencil', 'Web', 'Prop', 'Khaki', 'Ochre'):
            target = 'MB.AlAnodized7075'
        if target is None:
            # nearest palette colour for any unseen material
            best, bd = 'MB.Gunmetal', 1e9
            for pn, rgb in PALETTE_RGB.items():
                d = sum((col[k] - rgb[k]) ** 2 for k in range(3))
                if d < bd:
                    best, bd = pn, d
            target = best
        out[n] = target
    return out


def build_palette():
    mats = {}
    for n in PALETTE:
        m = bpy.data.materials.get(n) or bpy.data.materials.new(n)
        m.use_nodes = True
        b = m.node_tree.nodes.get('Principled BSDF')
        rgb = PALETTE_RGB[n]
        metal = 0.65 if ('Titanium' in n or 'Steel' in n or 'Inconel' in n) else (
            0.05 if n in ('MB.AlAnodized7075', 'MB.SafetyRed') else 0.0)
        rough = 0.35 if n == 'MB.SapphireGlass' else (0.52 if metal > 0.3 else 0.70)
        if b:
            b.inputs['Base Color'].default_value = (*rgb, 1.0)
            b.inputs['Metallic'].default_value = metal
            b.inputs['Roughness'].default_value = rough
        m.diffuse_color = (*rgb, 1.0)
        mats[n] = m
    return mats


def mesh_from_arrays(name, V, T, mat_idx, materials):
    V = np.asarray(V, np.float32)
    T = np.asarray(T, np.int32)
    me = bpy.data.meshes.new(name)
    me.vertices.add(len(V))
    me.vertices.foreach_set('co', V.ravel())
    me.loops.add(len(T) * 3)
    me.loops.foreach_set('vertex_index', T.ravel())
    me.polygons.add(len(T))
    me.polygons.foreach_set('loop_start', np.arange(0, len(T) * 3, 3, dtype=np.int32))
    me.polygons.foreach_set('loop_total', np.full(len(T), 3, dtype=np.int32))
    used = sorted(set(int(x) for x in np.unique(mat_idx)))
    slot_of = {m: i for i, m in enumerate(used)}
    remap = np.array([slot_of[int(x)] for x in mat_idx], dtype=np.int32)
    me.polygons.foreach_set('material_index', remap)
    for m in used:
        me.materials.append(materials[PALETTE[m]])
    me.update()
    me.validate(verbose=False)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def mesh_arrays(ob):
    me = ob.data
    me.calc_loop_triangles()
    nv = len(me.vertices)
    co = np.empty(nv * 3, np.float32)
    me.vertices.foreach_get('co', co)
    V = co.reshape(nv, 3)
    nt = len(me.loop_triangles)
    tri_v = np.empty(nt * 3, np.int32)
    tri_p = np.empty(nt, np.int32)
    me.loop_triangles.foreach_get('vertices', tri_v)
    me.loop_triangles.foreach_get('polygon_index', tri_p)
    T = tri_v.reshape(nt, 3)
    poly_m = np.empty(len(me.polygons), np.int32)
    me.polygons.foreach_get('material_index', poly_m)
    MI = poly_m[tri_p]
    return V, T, MI


def decimate_object(ob, target_tris):
    me = ob.data
    cur = sum(max(1, len(p.vertices) - 2) for p in me.polygons)
    if target_tris and cur > target_tris:
        mod = ob.modifiers.new('DEC', 'DECIMATE')
        mod.decimate_type = 'COLLAPSE'
        mod.ratio = max(0.001, float(target_tris) * 0.995 / float(cur))
        mod.use_collapse_triangulate = True
        bpy.context.view_layer.objects.active = ob
        bpy.ops.object.modifier_apply(modifier=mod.name)
    # ensure triangles
    me = ob.data
    bm = bmesh.new()
    bm.from_mesh(me)
    non_tri = [f for f in bm.faces if len(f.verts) > 3]
    if non_tri:
        bmesh.ops.triangulate(bm, faces=non_tri)
    bmesh.ops.dissolve_degenerate(bm, dist=1e-6, edges=bm.edges[:])
    bm.to_mesh(me)
    bm.free()
    me.update()
    for p in me.polygons:
        p.use_smooth = True
    return ob


def remove_object(ob):
    me = ob.data
    bpy.data.objects.remove(ob, do_unlink=True)
    if me and me.users == 0:
        bpy.data.meshes.remove(me)


def export_fbx_local(ob, path: Path):
    bpy.ops.object.select_all(action='DESELECT')
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.export_scene.fbx(
        filepath=str(path), use_selection=True, object_types={'MESH'},
        apply_unit_scale=True, apply_scale_options='FBX_SCALE_UNITS',
        axis_forward='-Y', axis_up='Z', mesh_smooth_type='FACE', bake_anim=False)


def export_glb_local(ob, path: Path):
    bpy.ops.object.select_all(action='DESELECT')
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True,
                              export_yup=True, export_extras=True, export_animations=False,
                              export_tangents=True)


def matrix_from_RT(R, t):
    M = np.eye(4)
    M[:3, :3] = R
    M[:3, 3] = t
    return M


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--source', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--tris', type=int, default=120000, help='total articulated triangle budget')
    ap.add_argument('--full-tris', type=int, default=39000, help='static catalogue mesh budget')
    ap.add_argument('--samples', type=int, default=20)
    ap.add_argument('--skip-render', action='store_true')
    args = ap.parse_args(sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else [])
    out = Path(args.out).resolve()
    (out / 'parts').mkdir(parents=True, exist_ok=True)
    (out / 'verification').mkdir(parents=True, exist_ok=True)
    src = Path(args.source).resolve()

    bpy.ops.wm.open_mainfile(filepath=str(src))
    scene = bpy.context.scene
    scene.frame_set(1)
    bpy.context.view_layer.update()
    deps = bpy.context.evaluated_depsgraph_get()

    objs = {o.name: o for o in bpy.data.objects}
    animated = sorted(o.name for o in bpy.data.objects if o.type == 'MESH' and o.get('channel'))

    def anim_ancestor(o):
        p = o.parent
        while p is not None:
            if p.name in animated:
                return p.name
            p = p.parent
        return None

    # ---- rest-pose capture (all values in art world metres) ----------------
    src_meshes = [o for o in bpy.data.objects if o.type == 'MESH']
    rest_world = [np.array(o.matrix_world, float) for o in src_meshes]
    all_world = np.empty((0, 3), float)
    obj_data = {}
    for o, M in zip(src_meshes, rest_world):
        ev = o.evaluated_get(deps)
        me = ev.to_mesh()
        nv = len(me.vertices)
        if nv == 0:
            ev.to_mesh_clear()
            continue
        co = np.empty(nv * 3, np.float32)
        me.vertices.foreach_get('co', co)
        w = co.reshape(nv, 3).astype(float) @ M[:3, :3].T + M[:3, 3]
        all_world = np.vstack([all_world, w])
        ev.to_mesh_clear()
    xc, yc, zc = [(all_world[:, k].min() + all_world[:, k].max()) * 0.5 for k in range(3)]
    dims_user = (all_world[:, 2].max() - all_world[:, 2].min(),
                 all_world[:, 0].max() - all_world[:, 0].min(),
                 all_world[:, 1].max() - all_world[:, 1].min())
    W, D, H = round(dims_user[0], 3), round(dims_user[1], 3), round(dims_user[2], 3)
    print('FA18D source bounds centre', (xc, yc, zc), 'dims', dims_user, '->', (W, D, H), flush=True)

    def art_to_part(p):
        p = np.asarray(p, float)
        return np.stack([p[..., 2] - zc, p[..., 0] - xc, -(p[..., 1] - yc)], axis=-1)

    def part_to_B(p):
        p = np.asarray(p, float)
        return np.stack([p[..., 0], -p[..., 1], p[..., 2]], axis=-1)

    # palette remap
    src_mats = list(bpy.data.materials)
    remap = map_source_materials(src_mats)
    palette = build_palette()
    mat_slot_of_source = {m.name: PAL_INDEX[remap[m.name]] for m in src_mats}
    print('FA18D material remap slots used:', sorted(set(mat_slot_of_source.values())), flush=True)

    # ---- collect triangles per group --------------------------------------
    BODY = '__body__'
    groups = {BODY: {'verts': [], 'tris': [], 'mats': [], 'nverts': 0}}
    for name in animated:
        groups[name] = {'verts': [], 'tris': [], 'mats': [], 'nverts': 0}
    src_mesh_by_name = {o.name: (o, M) for o, M in zip(src_meshes, rest_world)}
    for o, M in zip(src_meshes, rest_world):
        g = o.name if o.name in groups else (anim_ancestor(o) or BODY)
        ev = o.evaluated_get(deps)
        me = ev.to_mesh()
        nv = len(me.vertices)
        if nv == 0:
            ev.to_mesh_clear()
            continue
        co = np.empty(nv * 3, np.float32)
        me.vertices.foreach_get('co', co)
        w = co.reshape(nv, 3).astype(float) @ M[:3, :3].T + M[:3, 3]
        part = art_to_part(w)
        B = part_to_B(part)
        if g != BODY:
            root_o = objs[g]
            root_art = np.array(root_o.matrix_world, float)
            pivot_part = art_to_part(root_art[:3, 3])
            pivot_B = part_to_B(pivot_part)
            B = B - pivot_B
        me.calc_loop_triangles()
        nt = len(me.loop_triangles)
        if nt == 0:
            ev.to_mesh_clear()
            continue
        tri_v = np.empty(nt * 3, np.int32)
        tri_p = np.empty(nt, np.int32)
        me.loop_triangles.foreach_get('vertices', tri_v)
        me.loop_triangles.foreach_get('polygon_index', tri_p)
        T = tri_v.reshape(nt, 3).astype(np.int32) + groups[g]['nverts']
        poly_m = np.empty(len(me.polygons), np.int32)
        me.polygons.foreach_get('material_index', poly_m)
        src_mat_names = [mm.name if mm else '' for mm in me.materials]
        src_idx = poly_m[tri_p]
        # material index per triangle -> palette slot
        if src_mat_names:
            table = np.array([mat_slot_of_source.get(n, 2) for n in src_mat_names], np.int32)
            MI = table[np.clip(src_idx, 0, len(table) - 1)]
        else:
            MI = np.full(nt, 2, np.int32)
        groups[g]['verts'].append(B.astype(np.float32))
        groups[g]['tris'].append(T)
        groups[g]['mats'].append(MI)
        groups[g]['nverts'] += nv
        ev.to_mesh_clear()
    for g, d in groups.items():
        d['V'] = np.vstack(d['verts']) if d['verts'] else np.zeros((0, 3), np.float32)
        d['T'] = np.vstack(d['tris']) if d['tris'] else np.zeros((0, 3), np.int32)
        d['MI'] = np.concatenate(d['mats']) if d['mats'] else np.zeros((0,), np.int32)
        d['src_tris'] = int(len(d['T']))
        d['pivot_B'] = np.zeros(3)
        if g != BODY:
            root_art = np.array(objs[g].matrix_world, float)
            pivot_part = art_to_part(root_art[:3, 3])
            d['pivot_B'] = part_to_B(pivot_part)
        del d['verts'], d['tris'], d['mats']

    # ---- sample motion actions (local transforms at timeline frames) ------
    def sample_actions(objs_wanted, frames=range(1, 193, 2)):
        base = {}
        for n in objs_wanted:
            o = objs[n]
            base[n] = {'loc': np.array(o.location, float), 'q': np.array(o.rotation_quaternion, float)}
        samples = {n: [] for n in objs_wanted}
        for f in list(frames) + [192]:
            scene.frame_set(f)
            bpy.context.view_layer.update()
            for n in objs_wanted:
                o = objs[n]
                q = np.array(o.rotation_quaternion, float)
                loc = np.array(o.location, float)
                # local delta rotation R0^-1 * R(f)
                R0 = quat_to_mat(base[n]['q'])
                Rq = quat_to_mat(q)
                dR = R0.T @ Rq
                dl = loc - base[n]['loc']
                samples[n].append((f, dR, dl))
        return base, samples

    base_m, samples = sample_actions(animated)
    scene.frame_set(1)
    bpy.context.view_layer.update()

    def rot_angle_axis_from_R(dR):
        # axis-angle in radians (angle always positive)
        tr = float(np.trace(dR))
        c = max(-1.0, min(1.0, (tr - 1.0) * 0.5))
        ang = math.acos(c)
        if ang < 1e-8:
            return 0.0, np.array([1.0, 0.0, 0.0])
        ax = np.array([dR[2, 1] - dR[1, 2], dR[0, 2] - dR[2, 0], dR[1, 0] - dR[0, 1]], float)
        return ang, ax / max(np.linalg.norm(ax), 1e-12)

    # local translation vector in art object frame for the strongest demo sample
    def peak_translation(n):
        q0 = base_m[n]['q']
        R0 = quat_to_mat(q0)
        best = None
        for f, dR, dl in samples[n]:
            ln = float(np.linalg.norm(dl))
            if best is None or ln > best[0] + 1e-9:
                best = (ln, f, dl.copy())
        ln, f, dl = best
        local_art = R0.T @ dl
        return local_art, ln, f

    def peak_rotation_deg(n):
        best = 0.0
        best_signed = 0.0
        for f, dR, dl in samples[n]:
            ang, ax = rot_angle_axis_from_R(dR)
            # signed X component (almost all action channels rotate around local X)
            ang_x = ang * float(ax[0])
            if abs(ang_x) > abs(best_signed):
                best_signed = ang_x
            best = max(best, ang)
        return math.degrees(best_signed), math.degrees(best)

    # ---- articulation descriptors -----------------------------------------
    # order: animated parents first
    ordered = []
    def visit(n):
        if n in ordered:
            return
        p = objs[n].parent
        while p is not None:
            if p.name in animated:
                visit(p.name)
                break
            p = p.parent
        ordered.append(n)
    for n in animated:
        visit(n)

    comps = []
    idx_of_name = {}
    ue_axis_y = np.array([0.0, 1.0, 0.0])   # A * (art local X)
    ue_axis_z = np.array([0.0, 0.0, 1.0])   # -A * (art local Y) == +Z numeric
    for i, n in enumerate(ordered):
        idx_of_name[n] = i
        o = objs[n]
        parent_anim = None
        p = o.parent
        while p is not None:
            if p.name in animated:
                parent_anim = p.name
                break
            p = p.parent
        par_idx = idx_of_name[parent_anim] if parent_anim is not None else -1
        # part-space rest world transform of object
        def part_world(art_M):
            R = art_M[:3, :3]
            t = art_to_part(art_M[:3, 3])
            return matrix_from_RT(A3 @ R @ A3.T, t)
        Pw = part_world(np.array(o.matrix_world, float))
        R0_part = Pw[:3, :3]
        if parent_anim is not None:
            Pp = part_world(np.array(objs[parent_anim].matrix_world, float))
            parent_pivot = Pp[:3, 3]
        else:
            parent_pivot = np.zeros(3)
        # Component FBX vertices are exported in part axes relative to their own
        # pivot (B_world - pivot_B), NOT in the source object's local axes.  The
        # runtime chain therefore stores part-frame rest offsets with identity
        # rest rotation; each motion axis / translation below is rotated by the
        # source object's rest orientation into that same part-frame convention.
        rest_q = np.array([0.0, 0.0, 0.0, 1.0])
        rest_t_cm = (Pw[:3, 3] - parent_pivot) * 100.0
        comp = {
            'index': i, 'name': n, 'id': slug(n), 'asset': 'SM_fa18d_p_' + slug(n),
            'parent': par_idx, 'rest_loc_cm': [round(float(x), 4) for x in rest_t_cm],
            'rest_quat_xyzw': [round(float(x), 7) for x in rest_q],
        }
        ch = o.get('channel')
        preview = float(o.get('preview', 0.0) or 0.0)
        motion = None
        # --- control surfaces & primary flight controls (physical channels) ---
        if n.startswith('Aileron.'):
            side = n[-1]
            motion = ('rot', 'Aileron' + side, ue_axis_y, 1.0, 'deg')
        elif n.startswith('Flap.'):
            side = n[-1]
            motion = ('rot', 'Flap' + side, ue_axis_y, 1.0, 'deg')
        elif n.startswith('LE.'):
            motion = ('rot', 'Slat', ue_axis_y, -1.0, 'deg')
        elif n.startswith('Stabilator.'):
            side = n[-1]
            motion = ('rot', 'Stabilator' + side, ue_axis_y, 1.0, 'deg')
        elif n.startswith('Rudder.'):
            side = n[-1]
            motion = ('rot', 'Rudder' + side, ue_axis_y, 1.0, 'deg')
        elif n == 'Brake.Dorsal':
            motion = ('rot', 'SpeedBrake', ue_axis_y, -1.0, 'deg')
        elif n == 'Brake.Strut':
            motion = ('rot', 'SpeedBrake', ue_axis_y, -60.56 / 54.0, 'deg')
        elif n == 'Brake.Rod':
            local_art, ln, f = peak_translation(n)
            vec_ue_cm = A3 @ local_art * 100.0
            motion = ('trans', 'SpeedBrake', vec_ue_cm / 54.0, 'deg')
        # --- landing gear ---
        elif n in ('Strut.L', 'Strut.R'):
            motion = ('rot', 'Retract', ue_axis_y, 106.9, '01')
        elif n == 'Strut.N':
            motion = ('rot', 'Retract', ue_axis_y, 98.2, '01')
        elif n == 'Knee.L':
            motion = ('rot', 'Retract', ue_axis_y, 31.84, '01')
        elif n == 'Knee.R':
            motion = ('rot', 'Retract', ue_axis_y, -31.84, '01')
        elif n == 'NoseStay.Sleeve':
            motion = ('rot', 'Retract', ue_axis_y, 42.28, '01')
        elif n == 'NoseStay.Stem':
            local_art, ln, f = peak_translation(n)
            vec_ue_cm = A3 @ local_art * 100.0
            motion = ('trans', 'Retract', vec_ue_cm, '01')
        elif n in ('Truck.L', 'Truck.R'):
            motion = ('rot', 'Truck', ue_axis_y, 7.0, '01')
        elif n in ('Scissor.L', 'Scissor.R'):
            motion = ('rot', 'Oleo', ue_axis_y, -8.0, '01')
        elif n == 'Scissor.N':
            motion = ('rot', 'Oleo', ue_axis_y, 9.0, '01')
        elif n.startswith('Oleo.'):
            local_art, ln, f = peak_translation(n)
            vec = A3 @ local_art
            norm = max(float(np.linalg.norm(vec)), 1e-9)
            stroke_m = abs(preview) if abs(preview) > 0.001 else float(np.linalg.norm(local_art))
            vec_ue_cm = vec / norm * stroke_m * 100.0
            motion = ('trans', 'Oleo', vec_ue_cm, '01')
        elif n.startswith('Door.Main.Shutter.'):
            ang, _ = peak_rotation_deg(n)
            art_gain = math.copysign(abs(preview) if abs(preview) > 0.1 else abs(ang), ang)
            motion = ('rot', 'PreDoorMain', ue_axis_y, -art_gain, '01')
        elif n.startswith('Door.N.Shutter.'):
            ang, _ = peak_rotation_deg(n)
            art_gain = math.copysign(abs(preview) if abs(preview) > 0.1 else abs(ang), ang)
            motion = ('rot', 'PreDoorNose', ue_axis_y, -art_gain, '01')
        elif n.startswith('Door.Main.'):
            ang, _ = peak_rotation_deg(n)
            art_gain = math.copysign(abs(preview) if abs(preview) > 0.1 else abs(ang), ang)
            motion = ('rot', 'DoorMain', ue_axis_y, -art_gain, '01')
        elif n.startswith('Door.N.'):
            ang, _ = peak_rotation_deg(n)
            art_gain = math.copysign(abs(preview) if abs(preview) > 0.1 else abs(ang), ang)
            motion = ('rot', 'DoorNose', ue_axis_y, -art_gain, '01')
        elif n == 'Steer.N':
            motion = ('rot', 'Steer', ue_axis_y, -1.0, 'deg')
        elif n == 'Launchbar':
            motion = ('rot', 'LaunchBarRetract', ue_axis_y, 36.0, '01')
        # --- canopy / ladder / hook / fold ---
        elif n == 'Canopy.Frame':
            motion = ('rot', 'Canopy', ue_axis_y, 31.0, '01')
        elif n.startswith('Canopy.Lift.'):
            motion = ('rot', 'Canopy', ue_axis_y, -3.24, '01')
        elif n.startswith('Canopy.Jack.'):
            local_art, ln, f = peak_translation(n)
            vec_ue_cm = A3 @ local_art * 100.0
            motion = ('trans', 'Canopy', vec_ue_cm, '01')
        elif n == 'Ladder.Swivel':
            motion = ('rot', 'Ladder', ue_axis_y, 89.0, '01')
        elif n == 'Ladder.Steps':
            motion = ('rot', 'Ladder', ue_axis_y, 70.0, '01')
        elif n == 'Hook':
            motion = ('rot', 'Hook', ue_axis_y, 31.0, '01')
        elif n == 'Wing.Outer.L':
            motion = ('rot', 'WingFold', ue_axis_y, -93.0, '01')
        elif n == 'Wing.Outer.R':
            motion = ('rot', 'WingFold', ue_axis_y, 93.0, '01')
        # --- engine ---
        elif n.startswith('Petal.') or n.startswith('Seal.'):
            motion = ('rot', 'Nozzle', ue_axis_y, -5.7, '01')
        elif n in ('Fan.L', 'Fan.R', 'Turbine.L', 'Turbine.R'):
            motion = ('rot', 'Rotor', ue_axis_z, 1.0, 'deg')
        elif n.startswith('Wheel.'):
            motion = ('rot', 'WheelSpin', ue_axis_y, -1.0, 'deg')
        if motion is None:
            raise RuntimeError('Unhandled animated object: ' + n + ' channel=' + str(ch))
        comp['motion_kind'] = motion[0]
        comp['channel'] = motion[1]
        comp['channel_index'] = CH_INDEX[motion[1]]
        if motion[0] == 'rot':
            axis_part = R0_part @ np.asarray(motion[2], float)
            comp['axis'] = [round(float(x), 5) for x in axis_part]
            comp['gain'] = round(float(motion[3]), 5)
        else:
            trans_part = R0_part @ np.asarray(motion[2], float)
            comp['trans_cm'] = [round(float(x), 4) for x in trans_part]
        comp['unit'] = motion[-1]
        comp['source_channel'] = ch
        comp['source_preview'] = preview
        comps.append(comp)

    # ---- group decimation budget & per-component FBX export ---------------
    keys = [BODY] + ordered
    budget = {BODY: min(max(args.tris // 2, 30000), args.tris - 90 * len(ordered))}
    parts_target = args.tris - budget[BODY]
    nonbody = list(ordered)
    alloc = {n: min(groups[n]['src_tris'], 90) for n in nonbody}
    extra = parts_target - sum(alloc.values())
    weights = {n: max(groups[n]['src_tris'] - alloc[n], 0) for n in nonbody}
    wsum = sum(weights.values())
    if extra > 0 and wsum > 0:
        for n in nonbody:
            alloc[n] += int(round(extra * weights[n] / wsum))
    # settle rounding against the largest part
    diff = parts_target - sum(alloc.values())
    if diff != 0:
        biggest = max(nonbody, key=lambda n: groups[n]['src_tris'])
        alloc[biggest] = max(40, alloc[biggest] + diff)
    budget.update(alloc)
    print('FA18D budgets body', budget[BODY], 'sum all', sum(budget.values()), 'parts', len(ordered), flush=True)

    decimated = {}
    part_stats = []
    for g in keys:
        d = groups[g]
        if d['src_tris'] == 0:
            if g == BODY:
                raise RuntimeError('Empty body group')
            decimated[g] = (np.zeros((0, 3), np.float32), np.zeros((0, 3), np.int32), np.zeros((0,), np.int32))
            continue
        nm = 'fa18d_asset' if g == BODY else ('fa18d_p_' + slug(g))
        ob = mesh_from_arrays(nm, d['V'], d['T'], d['MI'], palette)
        decimate_object(ob, budget[g])
        V, T, MI = mesh_arrays(ob)
        decimated[g] = (V, T, MI)
        if g == BODY:
            # Flight mode swaps the catalogue mesh for this body-only mesh and
            # attaches the animated component meshes below it.
            export_fbx_local(ob, out / 'parts' / 'SM_fa18d_body.fbx')
        else:
            p = out / 'parts' / (comps[idx_of_name[g]]['asset'] + '.fbx')
            export_fbx_local(ob, p)
            comps[idx_of_name[g]]['triangles'] = int(len(T))
            comps[idx_of_name[g]]['vertices'] = int(len(V))
            comps[idx_of_name[g]]['fbx_bytes'] = p.stat().st_size
            part_stats.append((g, len(T)))
        remove_object(ob)
    print('FA18D parts exported', len(part_stats), 'total part tris', sum(x[1] for x in part_stats),
          'body tris', len(decimated[BODY][1]), flush=True)

    # ---- full static mesh (rest pose) from decimated groups ----------------
    fv, ft, fm = [], [], []
    off = 0
    for g in keys:
        V, T, MI = decimated[g]
        if len(T) == 0:
            continue
        Bw = V.copy()
        if g != BODY:
            Bw = Bw + groups[g]['pivot_B'].astype(np.float32)
        fv.append(Bw)
        ft.append(T + off)
        fm.append(MI)
        off += len(Bw)
    FV = np.vstack(fv)
    FT = np.vstack(ft)
    FMI = np.concatenate(fm)
    # fixed 8 palette slots; ensure AlLithium exists at slot 0
    if not np.any(FMI == 0):
        FMI[0] = 0
    ob = mesh_from_arrays('fa18d', FV, FT, FMI, palette)
    # force all 8 palette slots on the catalogue mesh (ascending, slot 0 first)
    me = ob.data
    # remap material indices already point to global palette slots after compact slots? mesh_from_arrays compacted.
    cur_mats = [m.name for m in me.materials]
    old_poly = np.empty(len(me.polygons), np.int32)
    me.polygons.foreach_get('material_index', old_poly)
    name_for_old = {i: cur_mats[i] for i in range(len(cur_mats))}
    me.materials.clear()
    for pn in PALETTE:
        me.materials.append(palette[pn])
    me.polygons.foreach_set('material_index', np.array([PAL_INDEX[name_for_old[int(i)]] for i in old_poly], np.int32))
    me.update()
    decimate_object(ob, args.full_tris)
    V, T, MI = mesh_arrays(ob)
    # recentre / rescale to the exact declared envelope (rounded mm)
    lo, hi = V.min(axis=0), V.max(axis=0)
    cen = (lo + hi) * 0.5
    ext = np.maximum(hi - lo, 1e-6)
    target = np.array([W, D, H], float)  # B x=partX(up), y=partY(span), z=partZ(nose)
    V2 = (V - cen) * (target / ext)
    me.vertices.foreach_set('co', V2.astype(np.float32).ravel())
    # compact material slots to the palette slots that are actually used, keeping
    # ascending palette order so MB.AlLithium2195 stays in slot 0.
    V, T, MI = mesh_arrays(ob)
    used_full = sorted(set(int(x) for x in np.unique(MI)))
    cur_slots = [m.name for m in me.materials]
    if 0 not in used_full:
        used_full = [0] + used_full
    slot_of = {old: i for i, old in enumerate(used_full)}
    # map current polygon material indices (compacted in mesh_from_arrays) -> global palette idx -> new slot
    old_to_global = [PAL_INDEX[n] for n in cur_slots]
    new_poly = np.empty(len(me.polygons), np.int32)
    me.polygons.foreach_get('material_index', new_poly)
    new_poly = np.array([slot_of.get(old_to_global[int(x)], 0) for x in new_poly], np.int32)
    me.materials.clear()
    for old in used_full:
        me.materials.append(palette[PALETTE[old]])
    me.polygons.foreach_set('material_index', new_poly)
    me.update()
    if not me.validate(verbose=False):
        print('FA18D: full mesh validate repaired issues', flush=True)
    nt_full = len(me.polygons)
    full_slots = [PALETTE[old] for old in used_full]
    print('FA18D full static tris', nt_full, 'used palette slots', full_slots, flush=True)

    # ---- exports ----------------------------------------------------------
    glb_path = out / 'fa18d.glb'
    export_glb_local(ob, glb_path)
    with glb_path.open('rb') as stream:
        import struct
        _magic, _ver, _len, _jlen, _jtype = struct.unpack('<4sIII4s', stream.read(20))
        doc = json.loads(stream.read(_jlen))
    glb_tris = sum(doc['accessors'][prim['indices']]['count'] // 3
                   for m in doc['meshes'] for prim in m['primitives'])
    glb_slots = [m['name'] for m in doc['materials']]
    # unit-cube FBX
    fbx_path = out / 'SM_fa18d.fbx'
    co = np.empty(len(ob.data.vertices) * 3, np.float32)
    ob.data.vertices.foreach_get('co', co)
    co = co.reshape(-1, 3)
    saved = co.copy()
    co_s = co / np.array([W, D, H], np.float32)
    ob.data.vertices.foreach_set('co', co_s.ravel())
    ob.data.update()
    export_fbx_local(ob, fbx_path)
    ob.data.vertices.foreach_set('co', saved.ravel())
    ob.data.update()
    print('FA18D static exported glb tris', glb_tris, 'slots', glb_slots, flush=True)

    # Drop the source scene objects before preview rendering so only the new
    # catalogue mesh (and the temporary preview copy) is rendered/saved.
    for o in list(bpy.data.objects):
        if o is not ob:
            bpy.data.objects.remove(o, do_unlink=True)
    for act in list(bpy.data.actions):
        bpy.data.actions.remove(act)

    # UVs + render preview
    if not args.skip_render:
        bpy.ops.object.select_all(action='DESELECT')
        ob.select_set(True)
        bpy.context.view_layer.objects.active = ob
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_all(action='SELECT')
        try:
            bpy.ops.uv.smart_project(angle_limit=math.radians(66.0), island_margin=0.002)
        except Exception as exc:
            print('UV smart project skipped:', exc, flush=True)
        bpy.ops.object.mode_set(mode='OBJECT')
        # preview object in a right-handed display frame: nose -X, up +Z, right wing +Y
        # B coords (px, -py, pz) -> part (px, py, pz) -> display (-pz, py, px)
        pv = bpy.data.meshes.new('preview')
        pv.from_pydata([(-float(v.co.z), -float(v.co.y), float(v.co.x)) for v in ob.data.vertices], [],
                       [list(p.vertices) for p in ob.data.polygons])
        for m in ob.data.materials:
            pv.materials.append(m)
        for src_p, dst_p in zip(ob.data.polygons, pv.polygons):
            dst_p.material_index = src_p.material_index
            dst_p.use_smooth = True
        pv.update()
        pvo = bpy.data.objects.new('preview', pv)
        scene.collection.objects.link(pvo)
        # remove original temporarily from render
        ob.hide_render = True
        world = bpy.data.worlds.new('FA18D World')
        world.use_nodes = True
        bg = next((nd for nd in world.node_tree.nodes if nd.type == 'BACKGROUND'), None)
        if bg:
            bg.inputs[0].default_value = (0.035, 0.045, 0.065, 1.0)
            bg.inputs[1].default_value = 0.9
        scene.world = world
        scene.render.engine = 'CYCLES'
        scene.cycles.samples = args.samples
        scene.cycles.use_denoising = True
        scene.cycles.max_bounces = 4
        scene.render.resolution_x = 960
        scene.render.resolution_y = 960
        scene.render.resolution_percentage = 100
        scene.render.image_settings.file_format = 'PNG'
        scene.view_settings.exposure = -0.2

        def area(name, loc, target_, power, size, color):
            ld = bpy.data.lights.new(name, 'AREA')
            ld.energy = power
            ld.size = size
            ld.color = color
            lo = bpy.data.objects.new(name, ld)
            scene.collection.objects.link(lo)
            lo.location = loc
            lo.rotation_euler = (Vector(target_) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()

        area('Key', (-12.0, -15.0, 11.0), (0, 0, 0.2), 680, 9.0, (1.0, 0.94, 0.86))
        area('Rim', (14.0, 12.0, 9.0), (0, 0, 0.4), 760, 8.0, (0.62, 0.78, 1.0))
        area('Fill', (8.0, -18.0, 3.0), (0, 0, 0.2), 200, 10.0, (0.86, 0.92, 1.0))
        area('Top', (-2.0, 2.0, 16.0), (0, 0, 0.5), 320, 8.0, (1.0, 0.97, 0.92))
        cd = bpy.data.cameras.new('PreviewCam')
        cam = bpy.data.objects.new('PreviewCam', cd)
        scene.collection.objects.link(cam)
        scene.camera = cam
        cam.location = Vector((-19.0, -20.0, 8.6))
        tgt = Vector((0.2, 0.0, -0.15))
        cam.rotation_euler = (tgt - cam.location).to_track_quat('-Z', 'Y').to_euler()
        cd.lens = 58
        cd.clip_start = 0.1
        cd.clip_end = 500
        fm_mesh = bpy.data.meshes.new('floor')
        fm_mesh.from_pydata([(-80, -80, 0.0), (80, -80, 0.0), (80, 80, 0.0), (-80, 80, 0.0)], [], [(0, 1, 2, 3)])
        fmat = bpy.data.materials.new('Studio.Floor')
        fmat.use_nodes = True
        fb = fmat.node_tree.nodes.get('Principled BSDF')
        if fb:
            fb.inputs['Base Color'].default_value = (0.02, 0.026, 0.036, 1.0)
            fb.inputs['Roughness'].default_value = 0.85
        fm_mesh.materials.append(fmat)
        flo = bpy.data.objects.new('Studio floor', fm_mesh)
        scene.collection.objects.link(flo)
        # place floor just under the wheels: display z = px; lowest part x = -W/2
        flo.location.z = -W * 0.5 - 0.01
        scene.render.filepath = str(out / 'fa18d.png')
        bpy.ops.render.render(write_still=True)
        print('FA18D preview rendered', flush=True)
        bpy.data.objects.remove(pvo, do_unlink=True)
        bpy.data.objects.remove(cam, do_unlink=True)
        for nm in ('Key', 'Rim', 'Fill', 'Top'):
            if nm in bpy.data.objects:
                bpy.data.objects.remove(bpy.data.objects[nm], do_unlink=True)
        ob.hide_render = False
    else:
        # still make sure mesh vertices are original saved (not scaled) - already restored
        pass

    # save asset blend with only the catalogue mesh
    for o in list(bpy.data.objects):
        if o is not ob:
            bpy.data.objects.remove(o, do_unlink=True)
    ob.data.name = 'fa18d'
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=str(out / 'fa18d_asset.blend'), compress=True)

    # mechanisms.json
    rec = {
        'schema': 'cosmfoundry.mechanisms', 'schema_version': 1, 'units': 'metres',
        'asset_glb': 'fa18d.glb', 'axes': {'up': '+X (part frame)', 'span': '+Y', 'nose': '+Z'},
        'part_id': 'fa18d', 'designation': 'MB-X0-AER-FA18D-A-A', 'status': 'active',
        'part_type': 'AER', 'generator': 'aircraft', 'batch': 'P3',
        'size_m': [W, D, H], 'visual_envelope_m': [W, D, H],
        'geometry': {
            'archetype': 'F/A-18D Hornet two-seat carrier-capable multirole fighter',
            'source_scene': 'FA18D_source.blend (motion study, 255 mesh objects, 111 animated rigid groups)',
            'articulation_json': 'fa18d_articulation.json',
            'articulated_parts': 'parts/',
            'collision_hulls_json': 'fa18d_collision_hulls.json',
            'triangle_reduction': {'source_triangles': int(sum(g['src_tris'] for g in groups.values())),
                                   'catalogue_target': args.full_tris, 'catalogue_final': glb_tris,
                                   'articulated_target': args.tris,
                                   'articulated_final': int(sum(x[1] for x in part_stats) + len(decimated[BODY][1]))},
        },
        'statistics': {
            'components': 1, 'vertices': int(len(ob.data.vertices)), 'triangles': int(glb_tris),
            'slots': list(full_slots),
            'articulated_components': len(comps), 'articulated_triangles':
                int(sum(x[1] for x in part_stats) + len(decimated[BODY][1])),
            'source_mesh_objects': len([o for o in src_meshes]),
            'source_triangles': int(sum(g['src_tris'] for g in groups.values())),
            'min_x': round(float(-W / 2), 4), 'max_x': round(float(W / 2), 4),
            'min_z': round(float(-H / 2), 4), 'max_z': round(float(H / 2), 4),
        },
        'part_frame': {
            'bbox_centre_shift_from_source_art_m': [round(float(-zc), 4), round(float(-xc), 4), round(float(yc), 4)],
            'source_art_centre': [round(float(xc), 5), round(float(yc), 5), round(float(zc), 5)],
        },
    }
    (out / 'mechanisms.json').write_text(json.dumps(rec, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    art = {
        'schema': 'cosmfoundry.fa18d_articulation', 'schema_version': 1, 'units': 'metres',
        'channels': CHANNELS,
        'components': comps,
        'notes': 'Runtime relative transform = RestLocal * Delta(channel value); '
                 'rotation gains are degrees, translation vectors are centimetres per channel unit.',
    }
    (out / 'fa18d_articulation.json').write_text(json.dumps(art, ensure_ascii=False, indent=1) + '\n', encoding='utf-8')
    print('FA18D BUILD DONE full tris=%d articulated tris=%d parts=%d' % (
        glb_tris, rec['statistics']['articulated_triangles'], len(comps)), flush=True)


if __name__ == '__main__':
    main()
