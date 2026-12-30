"""Build the game-ready single-mesh F-35A from the opened-airflow art scene.

  blender --background Art/CF25R/f35a/F35A.blend \
      --python Tools/PartStudio/build_f35a.py -- --out Art/CF25R/f35a

Input : F35A.blend (Tools/PartStudio/build_f35a_airflow.py output, art frame
        -X nose / +Y left / +Z up).
Output: f35a_asset.blend, f35a.glb, SM_f35a.fbx, f35a.png, mechanisms.json in --out.
(f35a_asset.blend avoids colliding with the F35A.blend airflow master on case-insensitive disks.)
The mesh is converted to the catalogue part frame (+Z nose, +X lift/up,
+Y right), reduced to the fleet triangle budget, recoloured with the shared
MB.* palette (slot 0 = MB.AlLithium2195) and normalised for /Game/CF25.
"""
import json
import math
import struct
import sys
from pathlib import Path

import bpy
import bmesh
from mathutils import Matrix, Vector

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cf25r_kit as K  # noqa: E402

PALETTE_ORDER = ['MB.AlLithium2195', 'MB.AlAnodized7075', 'MB.Gunmetal', 'MB.Titanium6Al4V',
                 'MB.Carbon', 'MB.HeatTintedInconel', 'MB.Steel17-7', 'MB.SapphireGlass']

# Which cockpit objects remain (exterior canopy shell, frames, sills). The
# instrument panel, seat, harness, consoles and tub lining are hidden by the
# tinted canopy and would only waste the 40k triangle budget.
CB_KEEP = ('cb.Canopy.Gold', 'cb.Gasket.', 'cb.Sill.Mask', 'cb.Sill.Joint', 'cb.Sill.Apron',
           'cb.Windscreen.', 'cb.Aft.', 'cb.Brow.', 'cb.Dash.Cowl', 'cb.Dash.GlareEdge',
           'cb.Dash.Mask')


def remap_material(name):
    """Map an F-35A source material name to one of the eight MB palette slots."""
    n = name
    if n.startswith('F35   |') or n in ('fuselage', 'wing', 'flap', 'edge', 'tlFin', 'tlStab',
                                         'tlRudder', 'tlCuff', 'tlLip', 'tlBoom', 'tlSeam',
                                         'spine', 'cbSkin', 'tlRudderSeal'):
        return 'MB.AlAnodized7075'
    if n in ('radome', 'lip', 'chinEdge', 'chinBase', 'chineR', 'intakeBlack', 'optic',
             'cbGunmetal', 'tlFormationLight', 'light', 'navR', 'navG', 'tlLight'):
        return 'MB.Gunmetal'
    if n in ('inlet', 'intake', 'throat', 'seam', 'cbSeal', 'cbCharcoal', 'cbShell', 'cbBand',
             'cbGlassEdge', 'cbBrowTrim', 'cbCloth', 'cbStrap', 'cbRed', 'cbDisplay', 'cbTile',
             'cbBack', 'slat', 'chine', 'shEdge', 'shJoint', 'shHead', 'tlSeam'):
        if n in ('shEdge', 'shJoint', 'shHead'):
            return 'MB.AlLithium2195'
        return 'MB.Carbon'
    if n in ('nzSteel', 'nzLip', 'tlTape', 'skinTape', 'nzStud', 'bolt'):
        if n in ('nzStud', 'bolt'):
            return 'MB.AlLithium2195'
        return 'MB.Titanium6Al4V'
    if n in ('nzHeat', 'nzRim', 'nzSlate', 'nzStain', 'nzLiner', 'nzTile', 'nzBrass', 'nzTape',
             'cbFoil', 'cbOchre', 'cbTape', 'cbLens', 'cbIvory', 'cbStitch', 'cbAlloy'):
        if n in ('cbIvory', 'cbStitch', 'cbAlloy'):
            return 'MB.AlLithium2195'
        if n in ('cbOchre',):
            return 'MB.Steel17-7'
        return 'MB.HeatTintedInconel'
    if n in ('cbGlass', 'cbGlassEdge', 'sapphire', 'cbDisplay'):
        return 'MB.SapphireGlass'
    if n in ('nzWell', 'nzBlank', 'nzCarbon', 'nzSkirt', 'nzClamp', 'nzAsh'):
        return 'MB.Carbon'
    # default exterior detail (hinges, doors, ports, lights, fasteners)
    return 'MB.AlAnodisedFallback' if False else 'MB.Gunmetal'


def ensure_bsdf(m):
    m.use_nodes = True
    b = m.node_tree.nodes.get('Principled BSDF')
    if b is None:
        for n in list(m.node_tree.nodes):
            m.node_tree.nodes.remove(n)
        out = m.node_tree.nodes.new('ShaderNodeOutputMaterial')
        b = m.node_tree.nodes.new('ShaderNodeBsdfPrincipled')
        m.node_tree.links.new(b.outputs[0], out.inputs[0])
    return b


def build_palette():
    spec = json.loads((HERE.parents[1] / 'Art/CF25R/materials.json').read_text(encoding='utf-8'))
    mats = {}
    for name in PALETTE_ORDER:
        s = spec[name.split('.', 1)[1] if False else name]
        m = bpy.data.materials.new(name)
        bs = ensure_bsdf(m)
        bs.inputs['Base Color'].default_value = (*s['rgb'], 1.0)
        bs.inputs['Metallic'].default_value = s.get('metal', 0.0)
        bs.inputs['Roughness'].default_value = s.get('rough', 0.7)
        m.diffuse_color = (*s['rgb'], 1.0)
        mats[name] = m
    return mats


def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=str(HERE.parents[1] / 'Art/CF25R/f35a'))
    ap.add_argument('--tris', type=int, default=40000)
    ap.add_argument('--samples', type=int, default=24)
    args = ap.parse_args(argv)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    scene = bpy.context.scene

    # ---- collect kept mesh objects ----------------------------------------
    kept, dropped = [], []
    for o in list(bpy.data.objects):
        if o.type != 'MESH':
            continue
        if o.name.startswith('cb.') and not o.name.startswith(CB_KEEP):
            dropped.append(o.name)
            continue
        kept.append(o)
    print('F35A BUILD: kept', len(kept), 'dropped cockpit details', len(dropped), flush=True)

    palette = build_palette()
    # remap materials per object
    for o in kept:
        me = o.data
        old = [m.name if m else '' for m in me.materials]
        new_idx = []
        slots = []
        for name in old:
            target = remap_material(name)
            if target not in slots:
                slots.append(target)
            new_idx.append(target)
        for p in me.polygons:
            p.material_index = max(0, min(len(old) - 1, p.material_index))
        old_idx = list(p.material_index for p in me.polygons)
        me.materials.clear()
        for s in slots:
            me.materials.append(palette[s])
        slot_of = {s: i for i, s in enumerate(slots)}
        for p, oi in zip(me.polygons, old_idx):
            t = new_idx[oi] if oi < len(new_idx) else 'MB.AlAnodized7075'
            p.material_index = slot_of[t]

    # ---- join -------------------------------------------------------------
    bpy.ops.object.select_all(action='DESELECT')
    for o in bpy.data.objects:
        if o.type == 'MESH':
            o.select_set(False)
    for o in kept:
        o.select_set(True)
    active = bpy.data.objects['Wing.Box.L'] if 'Wing.Box.L' in bpy.data.objects else kept[0]
    bpy.context.view_layer.objects.active = active
    bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    obj.name = 'f35a'
    obj.data.name = 'f35a'
    # delete every remaining mesh / non-mesh
    for o in list(bpy.data.objects):
        if o is not obj:
            bpy.data.objects.remove(o, do_unlink=True)
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    # ---- palette order / slot assignment (exact 8 slots) ------------------
    me = obj.data
    old = [m.name for m in me.materials]
    old_poly = [p.material_index for p in me.polygons]
    me.materials.clear()
    for n in PALETTE_ORDER:
        me.materials.append(palette[n])
    idx_of = {n: i for i, n in enumerate(PALETTE_ORDER)}
    for p, oi in zip(me.polygons, old_poly):
        p.material_index = idx_of[old[oi]]
    print('F35A BUILD: joined polys', len(me.polygons), flush=True)

    # ---- decimate ---------------------------------------------------------
    cur = sum(len(p.vertices) - 2 for p in me.polygons)
    # collapse decimation ratio applies to the triangulated face count
    mod = obj.modifiers.new('LOD', 'DECIMATE')
    mod.decimate_type = 'COLLAPSE'
    mod.ratio = min(1.0, (args.tris * 0.99) / float(cur))
    mod.use_collapse_triangulate = True
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier=mod.name)
    me = obj.data
    # triangulate any leftover n-gons & count
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.dissolve_degenerate(bm, dist=1e-5, edges=bm.edges[:])
    bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])
    bm.to_mesh(me)
    bm.free()
    me.update()
    tris = len(me.polygons)
    print('F35A BUILD: decimated tris', tris, flush=True)

    # prune empty material slots (keep at least the 8 palette names used)
    used = sorted({p.material_index for p in me.polygons})
    if len(used) < 5:
        raise RuntimeError('palette uses fewer than 5 slots: %s' % used)
    print('F35A BUILD: used slot indices', used, [PALETTE_ORDER[i] for i in used], flush=True)

    # ---- convert art frame (x tail, y left, z up) -> part frame ----------
    # part X = up (art z), part Y = span (art y), part Z = nose/forward (-art x)
    for v in me.vertices:
        x, y, z = v.co
        v.co = Vector((z, y, -x))
    # drop unused slots while keeping ascending order (slot 0 stays first)
    if len(used) < len(PALETTE_ORDER):
        old = [m.name for m in me.materials]
        old_poly = [p.material_index for p in me.polygons]
        keep = sorted(used)
        new_index = {old_i: new_i for new_i, old_i in enumerate(keep)}
        me.materials.clear()
        for i in keep:
            me.materials.append(palette[old[i]])
        for p, oi in zip(me.polygons, old_poly):
            p.material_index = new_index[oi]
    me.update()

    # ---- centre and measure the visual envelope ---------------------------
    xs = [v.co.x for v in me.vertices]
    ys = [v.co.y for v in me.vertices]
    zs = [v.co.z for v in me.vertices]
    lo = Vector((min(xs), min(ys), min(zs)))
    hi = Vector((max(xs), max(ys), max(zs)))
    center = (lo + hi) * 0.5
    dims = hi - lo
    # round envelope to mm; rescale mm-level differences so bounds fill it
    W, D, H = round(dims.x, 3), round(dims.y, 3), round(dims.z, 3)
    for v in me.vertices:
        v.co.x = (v.co.x - center.x) * (W / dims.x)
        v.co.y = (v.co.y - center.y) * (D / dims.y)
        v.co.z = (v.co.z - center.z) * (H / dims.z)
    me.update()
    print('F35A BUILD: envelope W=%.3f D=%.3f H=%.3f' % (W, D, H), flush=True)

    # simple UVs (untextured palette materials; keeps export well-formed)
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    try:
        bpy.ops.uv.smart_project(angle_limit=math.radians(66.0), island_margin=0.002)
    except Exception as exc:  # pragma: no cover
        print('UV smart project skipped:', exc, flush=True)
    bpy.ops.object.mode_set(mode='OBJECT')
    for poly in me.polygons:
        poly.use_smooth = True
    me.update()

    # ---- exports ----------------------------------------------------------
    glb_path = out / 'f35a.glb'
    fbx_path = out / 'SM_f35a.fbx'
    K.export_glb(obj, glb_path)
    K.export_fbx_unit(obj, fbx_path, W, D, H)
    with glb_path.open('rb') as stream:
        _magic, _ver, _len, _jlen, _jtype = struct.unpack('<4sIII4s', stream.read(20))
        gltf_doc = json.loads(stream.read(_jlen))
    glb_tris = sum(gltf_doc['accessors'][prim['indices']]['count'] // 3
                   for m in gltf_doc['meshes'] for prim in m['primitives'])
    print('F35A BUILD: glb tris', glb_tris, '(mesh polys', tris, ')', flush=True)

    # ---- preview render (960 x 960, Cycles) --------------------------------
    K.init_materials_safe = None
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = args.samples
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.render.resolution_x = 960
    scene.render.resolution_y = 960
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.render.film_transparent = False
    world = bpy.data.worlds.new('F35A World')
    world.use_nodes = True
    bg = next((nd for nd in world.node_tree.nodes if nd.type == 'BACKGROUND'), None)
    if bg is None:
        bg = world.node_tree.nodes.new('ShaderNodeBackground')
        wo = next((nd for nd in world.node_tree.nodes if nd.type == 'OUTPUT_WORLD'), None) or world.node_tree.nodes.new('ShaderNodeOutputWorld')
        world.node_tree.links.new(bg.outputs[0], wo.inputs[0])
    bg.inputs[0].default_value = (0.035, 0.045, 0.065, 1.0)
    bg.inputs[1].default_value = 0.9
    scene.world = world
    scene.view_settings.exposure = 0.25
    # preview pose: undo the part-frame mapping so the nose points -X, up +Z
    preview_rot = Matrix.Rotation(math.radians(-90.0), 4, 'Y')
    # (x_p,y_p,z_p) -> (-z_p, y_p, x_p): nose (+z_p) -> -X, up (+x_p) -> +Z
    preview_rot = Matrix(((-0.0, 0.0, -1.0, 0.0), (0.0, 1.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0), (0, 0, 0, 1)))
    obj.matrix_world = preview_rot
    bpy.context.view_layer.update()

    def area(name, loc, target, power, size, color):
        ld = bpy.data.lights.new(name, 'AREA')
        ld.energy = power
        ld.size = size
        ld.color = color
        o = bpy.data.objects.new(name, ld)
        scene.collection.objects.link(o)
        o.location = loc
        o.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()

    area('Key', (-11.0, -15.0, 11.0), (0, 0, 0.2), 1900, 9.0, (1.0, 0.94, 0.86))
    area('Rim', (13.0, 11.0, 8.0), (0, 0, 0.2), 2300, 8.0, (0.62, 0.78, 1.0))
    area('Fill', (8.0, -17.0, 3.0), (0, 0, 0.0), 650, 10.0, (0.86, 0.92, 1.0))
    area('Top', (-2.0, 2.0, 15.0), (0, 0, 0.5), 950, 8.0, (1.0, 0.97, 0.92))
    cd = bpy.data.cameras.new('PreviewCam')
    cam = bpy.data.objects.new('PreviewCam', cd)
    scene.collection.objects.link(cam)
    scene.camera = cam
    cam.location = Vector((-17.5, -18.5, 8.2))
    target = Vector((0.6, 0.0, 0.1))
    cam.rotation_euler = (target - cam.location).to_track_quat('-Z', 'Y').to_euler()
    cd.lens = 54
    cd.clip_start = 0.1
    cd.clip_end = 500
    # ground plane
    fm = bpy.data.meshes.new('floor')
    fm.from_pydata([(-80, -80, -1.70), (80, -80, -1.70), (80, 80, -1.70), (-80, 80, -1.70)], [], [(0, 1, 2, 3)])
    fmat = bpy.data.materials.new('Studio.Floor')
    fb = ensure_bsdf(fmat)
    fb.inputs['Base Color'].default_value = (0.02, 0.026, 0.036, 1)
    fb.inputs['Roughness'].default_value = 0.85
    fm.materials.append(fmat)
    floor = bpy.data.objects.new('Studio floor', fm)
    scene.collection.objects.link(floor)
    scene.render.filepath = str(out / 'f35a.png')
    bpy.ops.render.render(write_still=True)
    print('F35A BUILD: rendered preview', flush=True)

    # ---- record + blend ---------------------------------------------------
    rec = {
        'schema': 'cosmfoundry.mechanisms', 'schema_version': 1, 'units': 'metres',
        'asset_glb': 'f35a.glb', 'axes': {'up': '+X (part frame)', 'span': '+Y', 'nose': '+Z'},
        'part_id': 'f35a', 'designation': 'MB-X0-AER-F35A-A-A', 'status': 'active',
        'part_type': 'AER', 'generator': 'aircraft', 'batch': 'P3',
        'size_m': [W, D, H], 'visual_envelope_m': [W, D, H],
        'geometry': {
            'archetype': 'F-35A Lightning II single-piece airframe (opened DSI intakes + F135 turbofan)',
            'source_scene': 'F35A.blend (art frame -X nose, +Y left, +Z up)',
            'airflow_report': 'airflow_report.json',
            'intakes': {
                'baffles_removed': ['DSI.Baffle.L', 'DSI.Baffle.R'],
                'ducts': ['Airflow.SDuct.L', 'Airflow.SDuct.R'],
                'plenum': 'Airflow.InletPlenum', 'duct_wall_m': 0.028, 'engine_axis': [0.0, 0.0],
            },
            'engine': {
                'layout': 'two-spool low-bypass afterburning turbofan (F135-class, visual model)',
                'fan_stages': 3, 'compressor_stages': 6, 'turbine_stages': 3,
                'afterburner_flame_holder_rings': 3, 'nozzle': 'existing 15-petal assembly, backdrop discs removed',
                'removed_backdrop_objects': 52,
            },
            'triangle_reduction': {'source_triangles': 729298, 'target_triangles': args.tris, 'final_triangles': glb_tris},
        },
        'statistics': {
            'components': 1, 'vertices': len(me.vertices), 'triangles': glb_tris,
            'slots': [m.name for m in me.materials],
            'min_x': round(min(v.co.x for v in me.vertices), 6), 'max_x': round(max(v.co.x for v in me.vertices), 6),
            'min_z': round(min(v.co.z for v in me.vertices), 6), 'max_z': round(max(v.co.z for v in me.vertices), 6),
            'max_radius_m': round(max(math.hypot(v.co.y, v.co.x) for v in me.vertices), 6),
            'center_origin_shift': [0.0, 0.0, 0.0],
        },
    }
    (out / 'mechanisms.json').write_text(json.dumps(rec, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    # save clean blend with the finished single mesh (preview pose reset)
    obj.matrix_world = Matrix.Identity(4)
    for o in list(bpy.data.objects):
        if o is not obj and o.type in ('LIGHT', 'CAMERA', 'MESH'):
            bpy.data.objects.remove(o, do_unlink=True)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=str(out / 'f35a_asset.blend'), compress=True)
    print('F35A BUILD DONE tris=%d verts=%d slots=%d size=(%.3f, %.3f, %.3f)' % (
        glb_tris, len(me.vertices), len(me.materials), W, D, H), flush=True)


if __name__ == '__main__':
    main()
