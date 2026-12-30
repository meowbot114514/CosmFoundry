"""Blender 5.2: blender -b --factory-startup --python-exit-code 1 -P Tools/PartStudio/build_fleet.py -- P1"""
import argparse
import importlib
import json
import math
import struct
import sys
from pathlib import Path

import bpy
import bmesh
from mathutils import Matrix, Vector

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import cf25r_kit as K
from fleet_inventory import ART, collect, select


def separate_extension(model, file):
    """Export an addressable C5 skirt without duplicating geometry in the UE mesh."""
    scene = bpy.context.scene
    bpy.ops.object.select_all(action='DESELECT')
    temporary = []
    for moving in (False, True):
        mesh = model.data.copy()
        mesh.name = model.name + ('_extension' if moving else '_head')
        bm = bmesh.new()
        bm.from_mesh(mesh)
        flag = bm.faces.layers.int.get('cf_extension')
        if flag is None:
            raise ValueError('Missing extension group on ' + model.name)
        bmesh.ops.delete(bm, geom=[f for f in bm.faces if bool(f[flag]) != moving], context='FACES')
        assert bm.faces and all(v.link_faces for v in bm.verts)
        bm.to_mesh(mesh)
        bm.free()
        obj = bpy.data.objects.new(model.name + ('_extension' if moving else '_head'), mesh)
        scene.collection.objects.link(obj)
        obj.select_set(True)
        temporary.append(obj)
    bpy.context.view_layer.objects.active = temporary[0]
    bpy.ops.export_scene.gltf(filepath=str(file), export_format='GLB', use_selection=True,
                              export_yup=True, export_extras=True, export_animations=False,
                              export_tangents=True)
    for obj in temporary:
        mesh = obj.data
        bpy.data.objects.remove(obj, do_unlink=True)
        bpy.data.meshes.remove(mesh)
    bpy.context.view_layer.objects.active = model
    model.select_set(True)


def photograph(scene, verts, pid, out, size, samples):
    # Meter- and centimetre-scale parts get the same softbox angles and framing.
    studio = K.Studio(lights_scale=1.1)
    distance = max(size)
    for lamp in studio.coll.objects:
        if lamp.type == 'LIGHT':
            lamp.location *= distance / 2.5
            lamp.data.size *= distance / 2.5
            lamp.data.energy *= (distance / 2.5)**2
    view = (1.15, -1.95, .82)
    if pid.startswith(('solar_', 'docking_', 'battery_', 'adapter', 'decoupler_', 'antenna_')):
        view = (.96, -1.42, 1.60)
    if pid.startswith(('heat_shield', 'engine_', 'srb_')) or pid in {'cfp-000023', 'cfp-000037'}:
        view = (.89, -2.1, -.80)
    if pid.startswith(('landing_leg', 'fin_', 'wing_')) or pid in ('ladder', 'materials', 'radial_decoupler'):
        view = (1.92, -1.3, .69)
    if pid in ('cfp-000019', 'cfp-000033', 'cfp-000007'):
        view = (2.12, -1.0, .76)
    eye = Vector(view).normalized()
    back = (-eye).to_track_quat('-Z', 'Y')
    pts = [back.inverted() @ v for v in verts]
    lo = Vector([min(p[k] for p in pts) for k in range(3)])
    hi = Vector([max(p[k] for p in pts) for k in range(3)])
    aim = back @ ((lo + hi) * .5)
    studio.cam.data.type = 'ORTHO'
    studio.cam.data.ortho_scale = max(hi.x - lo.x, hi.y - lo.y) * 1.19
    studio.cam.data.clip_start = .001
    studio.cam.data.clip_end = max(300., distance * 20)
    scene.cycles.samples = samples
    scene.cycles.max_bounces = 4
    scene.cycles.seed = 12
    scene.render.image_settings.color_depth = '8'
    studio.render(out, pid, aim + eye * (distance * 3.5), aim, 55, 960, 960, floor=False)


def build(spec, args):
    pid, dim = spec['part_id'], spec['size_m']
    out = args.output / pid
    files = [out / (pid + ext) for ext in ('.blend', '.glb', '.png')]
    files += [out / ('SM_' + pid + '.fbx'), out / 'mechanisms.json']
    if any(f.exists() for f in files) and not args.replace:
        if all(f.is_file() and f.stat().st_size > 200 for f in files):
            print('ALREADY EXPORTED:', pid, flush=True)
            return
        raise FileExistsError('Incomplete export for ' + pid + '; inspect before using --replace')
    out.mkdir(exist_ok=True, parents=True)
    scene = K.init_scene('MB / ' + pid, exposure=-.84)
    K.materials.clear()
    K.init_materials()
    K.start_group(pid)
    family = importlib.import_module('fleet_' + spec['generator'])
    details = family.build(pid, dim)
    if not isinstance(details, dict) or not details:
        raise ValueError('No mechanism data for ' + pid)
    json.dumps(details, allow_nan=False)
    skirt = details.get('extension_node_prefix')
    if skirt:
        for obj in K.group.objects:
            if obj.type == 'MESH':
                flag = obj.data.attributes.new('cf_extension', type='INT', domain='FACE')
                if obj.name.startswith(skirt):
                    for face in flag.data:
                        face.value = 1
    bpy.context.view_layer.update()
    model, verts, stats, bounds = K.bake_group(pid, *dim)
    for name, length in zip('xyz', dim):
        lo, hi = bounds[name]
        assert -length * .501 <= lo < -length * .48 and length * .48 < hi <= length * .501, (pid, name, lo, hi)
    assert 5 <= len(stats['slots']) <= 8 and stats['slots'][0] == 'MB.AlLithium2195', (pid, stats)
    assert all(math.isfinite(x) for v in verts for x in v)
    assert stats['triangles'] <= 40000
    model['collection'] = 'MB Fleet'
    model['batch'] = spec['batch']
    model['catalog_status'] = spec['status']
    model['dims_m'] = dim
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.quads_convert_to_tris(quad_method='BEAUTY', ngon_method='BEAUTY')
    bpy.ops.object.mode_set(mode='OBJECT')
    assert len(model.data.polygons) == stats['triangles']
    assert model.data.uv_layers.active is not None
    if skirt:
        separate_extension(model, files[1])
    else:
        K.export_glb(model, files[1])
    # Legacy FBX import reflects Y. Keep the -Y root shoe inboard on airfoils.
    flip = pid in {'cfp-000007', 'cfp-000019', 'cfp-000033'}
    turn = Matrix.Diagonal((-1., -1., 1., 1.))
    if flip:
        model.data.transform(turn)
    K.export_fbx_unit(model, files[3], *dim)
    if flip:
        model.data.transform(turn)
    with files[1].open('rb') as stream:
        magic, version, length, size, tag = struct.unpack('<4sIII4s', stream.read(20))
        assert magic == b'glTF' and version == 2 and length == files[1].stat().st_size and tag == b'JSON'
        gltf = json.loads(stream.read(size))
    assert len(gltf['meshes']) == (2 if skirt else 1)
    assert sum(gltf['accessors'][p['indices']]['count'] for m in gltf['meshes'] for p in m['primitives']) == stats['triangles'] * 3
    assert {mat['name'] for mat in gltf['materials']} == set(stats['slots'])
    photograph(scene, verts, pid, out, dim, args.samples)
    K.save_blend(out, pid)
    record = dict(schema='cosmfoundry.mechanisms', schema_version=1, units='metres',
                  asset_glb=files[1].name, axes={'up': '+Z'}, fbx_half_turn=flip,
                  geometry=details, statistics=stats, **spec)
    K.write_json(files[4], record)
    assert all(f.is_file() and f.stat().st_size > 200 for f in files)
    print('FLEET OK', spec['batch'], pid, stats['triangles'], 'tris,', len(stats['slots']), 'slots', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('targets', nargs='*', help='P1 P2 P3 P4 aux and/or exact IDs')
    parser.add_argument('--samples', type=int, default=8)
    parser.add_argument('--output', type=Path, default=ART)
    parser.add_argument('--replace', action='store_true', help='Regenerate specified models, including source scenes')
    args = parser.parse_args(sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else [])
    if not bpy.app.background or args.samples < 1:
        parser.error('Background Blender and positive samples required')
    all_parts = collect()
    ids = select(all_parts, args.targets)
    if args.replace and not args.targets:
        parser.error('Specify a batch or exact ID for replacement')
    for pid in ids:
        if collect()[pid]['generator'] == 'aircraft':
            print('CUSTOM BUILD (run build_f35a_airflow.py + build_f35a.py):', pid, flush=True)
            continue
        build(all_parts[pid], args)
    print('FLEET COMPLETED', len(ids), flush=True)


if __name__ == '__main__':
    main()
