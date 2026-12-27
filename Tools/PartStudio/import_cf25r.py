"""UE 5.8 editor Python commandlet: import CF25R staging FBX + MB.* palette.

Run on the test/art-preview branch (fresh /Game/CF25 in this worktree):
  UnrealEditor-Cmd.exe CosmFoundry.uproject -EnablePlugins=PythonScriptPlugin -run=pythonscript
      -script=Tools/PartStudio/import_cf25r.py -unattended -nullrhi -nop4
      -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0
"""
from pathlib import Path
import json
import os
import unreal as u

src = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())) / 'Art' / 'CF25R'
dest = '/Game/CF25'
palette = json.loads((src / 'materials.json').read_text(encoding='utf-8'))
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
editing = u.MaterialEditingLibrary

mats = {}
lookup = {}


def make_material(token, props):
    """Create or rewrite one M_MB_* material from the palette.

    Re-running refreshes the graph in place so static mesh slot references stay valid.
    Non-zero rough_var / color_var add world-space noise variation so the surface is
    not a flat constant (mirrors CF25_REALISTIC_HARDWARE_SPEC §8).
    """
    name = 'M_' + token.replace('.', '_')
    existing = assets.does_asset_exist(dest + '/' + name)
    mat = assets.load_asset(dest + '/' + name) if existing else None
    if existing and mat:
        editing.delete_all_material_expressions(mat)
    else:
        mat = tools.create_asset(name, dest, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property('used_with_instanced_static_meshes', True)

    rough = float(props['rough'])
    var = float(props.get('rough_var', 0.0))
    cv = float(props.get('color_var', 0.0))
    noise = None
    if var > 0.0 or cv > 0.0:
        noise = editing.create_material_expression(mat, u.MaterialExpressionNoise, -980, 640)
        noise.set_editor_property('scale', 0.06)   # world-space cm basis: ~15 cm blotches
        noise.set_editor_property('levels', 3)     # adds fine octaves down to a few cm
        noise.set_editor_property('turbulence', False)  # soft mottling, not sharp ridges
        noise.set_editor_property('quality', 1)
        noise.set_editor_property('output_min', 0.0)
        noise.set_editor_property('output_max', 1.0)

    # Base color: optional subtle light/dark mottling (dust, coating variation).
    rgb = [float(c) for c in props['rgb']]
    if cv > 0.0 and noise is not None:
        c_lo = editing.create_material_expression(mat, u.MaterialExpressionConstant3Vector, -760, 40)
        c_lo.set_editor_property('constant', u.LinearColor(*(max(0.0, c * (1.0 - cv)) for c in rgb), 1.0))
        c_hi = editing.create_material_expression(mat, u.MaterialExpressionConstant3Vector, -760, 140)
        c_hi.set_editor_property('constant', u.LinearColor(*(min(1.0, c * (1.0 + cv)) for c in rgb), 1.0))
        lerp_c = editing.create_material_expression(mat, u.MaterialExpressionLinearInterpolate, -420, 80)
        assert editing.connect_material_expressions(c_lo, '', lerp_c, 'A')
        assert editing.connect_material_expressions(c_hi, '', lerp_c, 'B')
        assert editing.connect_material_expressions(noise, '', lerp_c, 'Alpha')
        assert editing.connect_material_property(lerp_c, '', u.MaterialProperty.MP_BASE_COLOR)
    else:
        c_node = editing.create_material_expression(mat, u.MaterialExpressionConstant3Vector, -350, 0)
        c_node.set_editor_property('constant', u.LinearColor(*rgb, 1.0))
        assert editing.connect_material_property(c_node, '', u.MaterialProperty.MP_BASE_COLOR)

    m_node = editing.create_material_expression(mat, u.MaterialExpressionConstant, -350, 220)
    m_node.set_editor_property('r', float(props['metal']))
    assert editing.connect_material_property(m_node, '', u.MaterialProperty.MP_METALLIC)

    # Specular scalar (0..1; UE 0.5 = 4% F0). Matte dielectric surfaces lower it
    # to cut the VAB's bright blue environment reflection on grazing angles.
    spec = float(props.get('spec', 0.5))
    s_node = editing.create_material_expression(mat, u.MaterialExpressionConstant, -350, 320)
    s_node.set_editor_property('r', spec)
    assert editing.connect_material_property(s_node, '', u.MaterialProperty.MP_SPECULAR)

    # Roughness: optional +-rough_var noise variation.
    if var > 0.0 and noise is not None:
        lo = editing.create_material_expression(mat, u.MaterialExpressionConstant, -760, 470)
        lo.set_editor_property('r', round(rough - var, 4))
        hi = editing.create_material_expression(mat, u.MaterialExpressionConstant, -760, 560)
        hi.set_editor_property('r', round(rough + var, 4))
        lerp = editing.create_material_expression(mat, u.MaterialExpressionLinearInterpolate, -420, 520)
        assert editing.connect_material_expressions(lo, '', lerp, 'A')
        assert editing.connect_material_expressions(hi, '', lerp, 'B')
        assert editing.connect_material_expressions(noise, '', lerp, 'Alpha')
        assert editing.connect_material_property(lerp, '', u.MaterialProperty.MP_ROUGHNESS)
        u.log('CF25R material {} rgb={} metal={} rough={} +-{} color +-{} spec={} (noise)'.format(
            name, props['rgb'], props['metal'], rough, var, cv, spec))
    else:
        node = editing.create_material_expression(mat, u.MaterialExpressionConstant, -350, 400)
        node.set_editor_property('r', rough)
        assert editing.connect_material_property(node, '', u.MaterialProperty.MP_ROUGHNESS)
        u.log('CF25R material {} rgb={} metal={} rough={} spec={} (flat)'.format(
            name, props['rgb'], props['metal'], rough, spec))
    editing.recompile_material(mat)
    assert assets.save_loaded_asset(mat)
    mats[token] = mat
    lookup[token.replace('.', '_')] = mat
    lookup[token] = mat


# Targeted imports reuse the installed palette without rewriting unrelated materials.
fins_only = os.environ.get('COSM_FINS_ONLY') == '1'
adapters_only = os.environ.get('COSM_ADAPTERS_ONLY') == '1'
targeted = fins_only or adapters_only
for token, props in palette.items():
    if targeted:
        key = token.replace('.', '_')
        lookup[key] = assets.load_asset(dest + '/M_' + key)
    else:
        make_material(token, props)


def resolve_slot(raw):
    if raw in lookup:
        return lookup[raw]
    san = raw.replace('.', '_').replace(' ', '_')
    if san in lookup:
        return lookup[san]
    for key, mat in lookup.items():
        if san.endswith(key) or key.endswith(san):
            return mat
    return None


parts = ['decoupler_m', 'engine_forge', 'pod_mk2', 'tank_m', 'nose_cone_l',
         'cfp-000002', 'cfp-000004', 'cfp-000005', 'cfp-000006', 'cfp-000048', 'cfp-000049']
fins = ['fin_basic', 'fin_avionics', 'winglet', 'fin_large']
adapters = ['adapter_s', 'adapter', 'adapter_l']
parts = adapters if adapters_only else fins if fins_only else parts + fins + adapters
for pid in parts:
    name = 'SM_' + pid
    fbx = src / pid / (name + '.fbx')
    assert fbx.exists(), str(fbx)
    if not targeted and assets.does_asset_exist(dest + '/' + name):
        u.log('CF25R skip existing ' + name)
        continue
    task = u.AssetImportTask()
    task.filename = str(fbx)
    task.destination_path = dest
    task.destination_name = name
    task.automated = True
    task.replace_existing = targeted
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
    u.log('CF25R {} bounds extent={} origin={} sections={}'.format(
        name, bounds.box_extent, bounds.origin, mesh.get_num_sections(0)))
    assert mesh.get_name() == name, mesh.get_name()
    assert max(abs(bounds.origin.x), abs(bounds.origin.y), abs(bounds.origin.z)) < 1.0, bounds.origin
    slots = mesh.get_editor_property('static_materials')
    u.log('CF25R {} slots {}'.format(name, len(slots)))
    for i, slot in enumerate(slots):
        raw = str(slot.get_editor_property('material_slot_name'))
        mat = resolve_slot(raw)
        u.log('CF25R   slot {} raw={} -> {}'.format(i, raw, mat.get_name() if mat else 'NONE'))
        assert mat is not None, (name, raw)
        mesh.set_material(i, mat)
    assert assets.save_loaded_asset(mesh)
    u.log('CF25R imported ' + name)

editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem) or u.get_default_object(u.StaticMeshEditorSubsystem)
shape = None
for key in dir(u.ScriptCollisionShapeType):
    if key.replace('_', '').upper().endswith('DOP10Z'):
        shape = getattr(u.ScriptCollisionShapeType, key)
        break
assert shape is not None, 'DOP10Z shape missing'
for pid in parts:
    mesh = assets.load_asset(dest + '/SM_' + pid)
    assert mesh, pid
    if targeted and editor.get_convex_collision_count(mesh):
        # Reimport preserves an old hull even when the wing orientation changes.
        editor.remove_collisions(mesh)
    if editor.get_convex_collision_count(mesh) == 0:
        if pid in adapters:
            assert editor.set_convex_decomposition_collisions(mesh, 1, 64, 100000), pid
        else:
            assert editor.add_simple_collisions(mesh, shape) >= 0, pid
        assets.save_loaded_asset(mesh)
    assert editor.get_convex_collision_count(mesh) > 0, pid
    u.log('CF25R collision {} hulls={}'.format(mesh.get_name(), editor.get_convex_collision_count(mesh)))
u.log('CF25R IMPORT PASS')
