"""Build the planet PBR master materials with the Unreal Python commandlet.

Run once when changing the material graphs:
  UnrealEditor-Cmd.exe CosmFoundry.uproject -EnablePlugins=PythonScriptPlugin
      -run=pythonscript -script=Tools/PlanetArt/BuildPlanetMaterials.py
      -unattended -nullrhi -nop4
Writes /Game/Cosm/Materials/Planet/M_Cosm_Terrain_Blend and M_Cosm_Ocean.
"""
from pathlib import Path
import unreal as ue

LIB = ue.MaterialEditingLibrary
ASSETS = ue.EditorAssetLibrary
TOOLS = ue.AssetToolsHelpers.get_asset_tools()
PATH = '/Game/Cosm/Materials/Planet'


def ensure_material(name):
    full = f'{PATH}/{name}'
    if ASSETS.does_asset_exist(full):
        mat = ASSETS.load_asset(full)
        LIB.delete_all_material_expressions(mat)
    else:
        mat = TOOLS.create_asset(name, PATH, ue.Material, ue.MaterialFactoryNew())
    mat.set_editor_property('two_sided', False)
    return mat


def connect(source, source_output, target, target_input):
    assert LIB.connect_material_expressions(source, source_output, target, target_input)


def connect_mask(custom, channels, prop, x, y):
    mask = LIB.create_material_expression(
        mat_global, ue.MaterialExpressionComponentMask, x, y)
    for channel in 'rgba':
        mask.set_editor_property(channel, channel in channels)
    connect(custom, '', mask, '')
    assert LIB.connect_material_property(mask, '', prop)
    return mask


def connect_constant(value, prop, x, y):
    node = LIB.create_material_expression(
        mat_global, ue.MaterialExpressionConstant, x, y)
    node.set_editor_property('r', value)
    assert LIB.connect_material_property(node, '', prop)
    return node


def build_terrain():
    global mat_global
    mat = ensure_material('M_Cosm_Terrain_Blend')
    mat_global = mat
    code = Path(__file__).with_name('PlanetTerrainPbr.hlsl').read_text(encoding='utf-8')
    custom = LIB.create_material_expression(
        mat, ue.MaterialExpressionCustom, -420, 0)
    custom.set_editor_property('description', 'PlanetTerrainPbr')
    custom.set_editor_property('code', code)
    custom.set_editor_property('output_type', ue.CustomMaterialOutputType.CMOT_FLOAT4)
    inputs = []
    for key in ('Tint', 'Planar', 'HeightMask', 'Relief'):
        slot = ue.CustomInput()
        slot.set_editor_property('input_name', key)
        inputs.append(slot)
    custom.set_editor_property('inputs', inputs)

    tint = LIB.create_material_expression(
        mat, ue.MaterialExpressionVertexColor, -900, -150)
    connect(tint, '', custom, 'Tint')
    for index, key in enumerate(('Planar', 'HeightMask', 'Relief')):
        uv = LIB.create_material_expression(
            mat, ue.MaterialExpressionTextureCoordinate, -900, index * 150)
        uv.set_editor_property('coordinate_index', index + 1)
        connect(uv, '', custom, key)

    assert LIB.connect_material_property(custom, '', ue.MaterialProperty.MP_BASE_COLOR)
    connect_constant(0.55, ue.MaterialProperty.MP_ROUGHNESS, -150, 140)
    connect_constant(0.0, ue.MaterialProperty.MP_METALLIC, -150, 300)
    connect_constant(0.38, ue.MaterialProperty.MP_SPECULAR, -150, 380)
    LIB.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log('PLANET MATERIAL SAVED: M_Cosm_Terrain_Blend')


def build_ocean():
    global mat_global
    mat = ensure_material('M_Cosm_Ocean')
    mat_global = mat
    tint = LIB.create_material_expression(
        mat, ue.MaterialExpressionVertexColor, -420, -80)
    assert LIB.connect_material_property(tint, '', ue.MaterialProperty.MP_BASE_COLOR)
    connect_constant(0.12, ue.MaterialProperty.MP_ROUGHNESS, -420, 140)
    connect_constant(0.0, ue.MaterialProperty.MP_METALLIC, -420, 260)
    connect_constant(0.65, ue.MaterialProperty.MP_SPECULAR, -420, 340)
    LIB.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log('PLANET MATERIAL SAVED: M_Cosm_Ocean')


def build_vertexcolor():
    """Single-sided unlit vertex-colour fallback for cosm.Planet.PbrMaterial=0.

    The engine VertexColorMaterial is two-sided, which let the inside of the
    far shell cover the SkyAtmosphere sky; a one-sided fallback keeps the
    terrain/sky composition identical to the PBR path without lighting."""
    global mat_global
    mat = ensure_material('M_Cosm_Terrain_VertexColor')
    mat_global = mat
    mat.set_editor_property('shading_model', ue.MaterialShadingModel.MSM_UNLIT)
    vc = LIB.create_material_expression(
        mat, ue.MaterialExpressionVertexColor, -420, -80)
    assert LIB.connect_material_property(vc, '', ue.MaterialProperty.MP_EMISSIVE_COLOR)
    LIB.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log('PLANET MATERIAL SAVED: M_Cosm_Terrain_VertexColor')


mat_global = None
build_terrain()
build_ocean()
build_vertexcolor()
