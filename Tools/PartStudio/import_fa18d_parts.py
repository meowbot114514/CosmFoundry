"""UE 5.8 commandlet: import the F/A-18D articulated component FBX set.

  UnrealEditor-Cmd.exe CosmFoundry.uproject -EnablePlugins=PythonScriptPlugin \
      -run=pythonscript -script=Tools/PartStudio/import_fa18d_parts.py -unattended -nullrhi

Imports Art/CF25R/fa18d/parts/SM_fa18d_*.fbx into /Game/CF25/fa18d/ with
their authored local pivots preserved.  Each mesh keeps its MB.* material
slots, mapped to the shared /Game/CF25/M_MB_* materials.  These are visual
components (no collision): the body mesh and the 111 animated groups are
attached and driven by AVessel's F/A-18D articulation system.
"""
from pathlib import Path
import sys

import unreal as u

sys.dont_write_bytecode = True
root = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
src_dir = root / 'Art' / 'CF25R' / 'fa18d' / 'parts'
dest = '/Game/CF25/fa18d'
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
if not assets.does_directory_exist('/Game/CF25'):
    raise RuntimeError('/Game/CF25 is missing')

palette = sorted({p.stem for p in (root / 'Content' / 'CF25').iterdir()
                  if p.suffix == '.uasset' and p.stem.startswith('M_MB_')})
lookup = {name: assets.load_asset('/Game/CF25/' + name) for name in palette}

files = sorted(src_dir.glob('SM_fa18d_*.fbx'))
assert len(files) >= 112, len(files)
imported = 0
for fbx in files:
    name = fbx.stem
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
    slots = mesh.get_editor_property('static_materials')
    assert len(slots) >= 1, (name, len(slots))
    for index, slot in enumerate(slots):
        raw = str(slot.get_editor_property('material_slot_name'))
        mat = lookup.get('M_' + raw.replace('.', '_'))
        if mat is None:
            for key, value in lookup.items():
                if raw.replace('.', '_') in key:
                    mat = value
                    break
        assert mat is not None, (name, raw)
        mesh.set_material(index, mat)
    if not assets.save_loaded_asset(mesh):
        raise RuntimeError('failed saving ' + name)
    imported += 1
    if imported % 20 == 0:
        u.log('FA18D IMPORT {} {}'.format(imported, name))

u.log('FA18D IMPORT PASS: {} meshes in {}'.format(imported, dest))
