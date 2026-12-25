"""UE 5.8 editor Python commandlet. Run once against an empty /Game/CF25."""
from pathlib import Path
import json
import unreal as u

src = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())) / 'Art' / 'CF25'
dest = '/Game/CF25'
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
editing = u.MaterialEditingLibrary
specs = json.loads((src/'parts.json').read_text())
palette = json.loads((src/'materials.json').read_text())
mats = {}

for token, props in palette.items():
    name = 'M_' + token.replace('.', '_')
    mat = assets.load_asset(dest+'/'+name) if assets.does_asset_exist(dest+'/'+name) else None
    if not mat:
        mat = tools.create_asset(name, dest, u.Material, u.MaterialFactoryNew())
        mat.set_editor_property('used_with_instanced_static_meshes', True)
        for key, prop, y in [('rgb',u.MaterialProperty.MP_BASE_COLOR,0),
                             ('metal',u.MaterialProperty.MP_METALLIC,220),
                             ('rough',u.MaterialProperty.MP_ROUGHNESS,400)]:
            vector = key == 'rgb'
            node = editing.create_material_expression(mat,
                u.MaterialExpressionConstant3Vector if vector else u.MaterialExpressionConstant,-350,y)
            node.set_editor_property('constant' if vector else 'r',
                u.LinearColor(*props[key],1.0) if vector else props[key])
            assert editing.connect_material_property(node,'',prop)
        editing.recompile_material(mat)
        assert assets.save_loaded_asset(mat)
    mats[token.replace('.','_')] = mat

for spec in specs:
    name = 'SM_' + spec['id']
    if assets.does_asset_exist(dest+'/'+name):
        raise RuntimeError('Refusing to replace existing asset ' + name)
    task = u.AssetImportTask()
    task.filename = str(src/(name+'.fbx'))
    task.destination_path = dest
    task.automated = True
    task.save = False
    opts = u.FbxImportUI()
    opts.automated_import_should_detect_type = False
    opts.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
    opts.import_mesh = True
    opts.import_as_skeletal = False
    opts.import_materials = False
    opts.import_textures = False
    opts.static_mesh_import_data.convert_scene_unit = True
    opts.static_mesh_import_data.combine_meshes = True
    opts.static_mesh_import_data.auto_generate_collision = False
    opts.static_mesh_import_data.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = opts
    tools.import_asset_tasks([task])
    mesh = next(obj for obj in task.get_objects() if isinstance(obj,u.StaticMesh))
    bounds = mesh.get_bounds()
    u.log('CF25 {} bounds {} center {} slots {}'.format(name,bounds.box_extent,bounds.origin,mesh.get_num_sections(0)))
    u.log('CF25 names '+str([str(s.get_editor_property('material_slot_name')) for s in mesh.get_editor_property('static_materials')]))
    assert mesh.get_name() == name
    for axis in 'xyz':
        assert abs(getattr(bounds.box_extent,axis)-50.0) < 0.05
        assert abs(getattr(bounds.origin,axis)) < 0.05
    slots = mesh.get_editor_property('static_materials')
    assert len(slots) == len(spec['material_slots'])
    for i, slot in enumerate(slots):
        token = str(slot.get_editor_property('material_slot_name')).replace('.','_')
        u.log('CF25 slot '+token)
        mesh.set_material(i,mats[token])
    assert assets.save_loaded_asset(mesh)
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem) or u.get_default_object(u.StaticMeshEditorSubsystem)
shape = next(getattr(u.ScriptCollisionShapeType,key) for key in dir(u.ScriptCollisionShapeType)
             if key.replace('_','').upper().endswith('DOP10Z'))
for spec in specs:
    mesh = assets.load_asset(dest+'/SM_'+spec['id'])
    assert mesh
    if editor.get_convex_collision_count(mesh)==0:
        assert editor.add_simple_collisions(mesh,shape) >= 0
        assets.save_loaded_asset(mesh)
    assert editor.get_convex_collision_count(mesh)>0
    u.log('CF25 PICK '+mesh.get_name())
u.log('CF25 IMPORT PASS')
