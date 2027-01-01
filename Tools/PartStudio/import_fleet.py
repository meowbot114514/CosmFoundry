"""UE 5.8 commandlet: import the active fleet FBX set into /Game/CF25.

Only P1-P3 (active catalogue IDs) are imported; reserved models stay in Art so
the catalogue and the shipped content keep the active fleet semantics. Re-runs replace
an existing mesh in place and re-cook one convex pick hull.
"""
from pathlib import Path
import os
import sys

import unreal as u

sys.dont_write_bytecode = True
root = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
sys.path.insert(0, str(root / 'Tools' / 'PartStudio'))
from fleet_inventory import ART, collect, select  # noqa: E402

dest = '/Game/CF25'
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem) or u.get_default_object(u.StaticMeshEditorSubsystem)

parts = collect()
active = select(parts, ['P1', 'P2', 'P3'])
auxiliary = sorted(pid for pid, spec in parts.items() if spec['status'] == 'auxiliary')
assert len(active) == 69 and set(active).isdisjoint(auxiliary), (len(active), auxiliary)
requested = (os.environ.get('COSM_FLEET_IDS') or '').split(',')
requested = [pid.strip() for pid in requested if pid.strip()]
if requested:
    assert set(requested) <= set(parts), requested
    targets = requested
elif os.environ.get('COSM_FLEET_AUX') == '1':
    targets = active + auxiliary
else:
    targets = active

palette = sorted({p.stem for p in (root / 'Content' / 'CF25').iterdir()
                  if p.suffix == '.uasset' and p.stem.startswith('M_MB_')})
lookup = {name: assets.load_asset(dest + '/' + name) for name in palette}

shape = None
for key in dir(u.ScriptCollisionShapeType):
    if key.replace('_', '').upper().endswith('DOP10Z'):
        shape = getattr(u.ScriptCollisionShapeType, key)
        break
assert shape is not None, 'DOP10Z collision shape missing'

imported = 0
for pid in targets:
    spec = parts[pid]
    if pid in active:
        assert spec['status'] == 'active', pid
    folder = ART / pid
    fbx = folder / ('SM_' + pid + '.fbx')
    assert fbx.is_file(), fbx
    name = 'SM_' + pid
    exists = assets.does_asset_exist(dest + '/' + name)
    task = u.AssetImportTask()
    task.filename = str(fbx)
    task.destination_path = dest
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = False
    opts = u.FbxImportUI()
    opts.automated_import_should_detect_type = False
    opts.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
    opts.import_mesh = True
    opts.import_as_skeletal = False
    opts.import_materials = False
    opts.import_textures = False
    opts.static_mesh_import_data.combine_meshes = True
    opts.static_mesh_import_data.convert_scene_unit = True
    opts.static_mesh_import_data.auto_generate_collision = False
    opts.static_mesh_import_data.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = opts
    tools.import_asset_tasks([task])
    mesh = next(obj for obj in task.get_objects() if isinstance(obj, u.StaticMesh))
    bounds = mesh.get_bounds()
    extent = bounds.box_extent
    assert max(abs(bounds.origin.x), abs(bounds.origin.y), abs(bounds.origin.z)) < 1.0, (pid, bounds.origin)
    # Authored parts fill 96-100% of the declared envelope; the offline
    # validator enforces the same band on the source GLB.
    assert all(47.0 < v <= 51.0 for v in (extent.x, extent.y, extent.z)), (pid, extent)
    slots = mesh.get_editor_property('static_materials')
    assert len(slots) >= 5, (pid, len(slots))
    for index, slot in enumerate(slots):
        raw = str(slot.get_editor_property('material_slot_name'))
        mat = lookup.get('M_' + raw.replace('.', '_'))
        if mat is None:
            for key, value in lookup.items():
                if raw.replace('.', '_') in key:
                    mat = value
                    break
        assert mat is not None, (pid, raw)
        mesh.set_material(index, mat)
    if editor.get_convex_collision_count(mesh):
        editor.remove_collisions(mesh)
    assert editor.add_simple_collisions(mesh, shape) >= 0, pid
    assert editor.get_convex_collision_count(mesh) > 0, pid
    assert assets.save_loaded_asset(mesh)
    imported += 1
    u.log('FLEET IMPORT {} {} slots={} replaced={}'.format(pid, len(slots), len(slots), exists))

u.log('FLEET IMPORT PASS: {} meshes'.format(imported))
