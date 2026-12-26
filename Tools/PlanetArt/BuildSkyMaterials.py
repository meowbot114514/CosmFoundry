"""Build the sky materials with the Unreal Python commandlet.

Run once when changing the material graphs:
  UnrealEditor-Cmd.exe CosmFoundry.uproject -EnablePlugins=PythonScriptPlugin
      -run=pythonscript -script=Tools/PlanetArt/BuildSkyMaterials.py
      -unattended -nullrhi -nop4
Writes /Game/Cosm/Materials/Sky/M_Cosm_GalaxyDome and M_Cosm_StarPhotosphere.
"""
import unreal as ue

LIB = ue.MaterialEditingLibrary
ASSETS = ue.EditorAssetLibrary
TOOLS = ue.AssetToolsHelpers.get_asset_tools()
PATH = '/Game/Cosm/Materials/Sky'


def ensure_material(name, blend_mode, two_sided):
    full = f'{PATH}/{name}'
    if ASSETS.does_asset_exist(full):
        mat = ASSETS.load_asset(full)
        LIB.delete_all_material_expressions(mat)
    else:
        mat = TOOLS.create_asset(name, PATH, ue.Material, ue.MaterialFactoryNew())
    mat.set_editor_property('shading_model', ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('blend_mode', blend_mode)
    mat.set_editor_property('two_sided', two_sided)
    return mat


def make_texture(mat, name, x, y):
    node = LIB.create_material_expression(
        mat, ue.MaterialExpressionTextureSampleParameter2D, x, y)
    node.set_editor_property('parameter_name', name)
    default_tex = ue.load_asset('/Engine/EngineResources/DefaultTexture')
    if default_tex:
        node.set_editor_property('texture', default_tex)
    return node


def make_scalar(mat, name, default, x, y):
    node = LIB.create_material_expression(
        mat, ue.MaterialExpressionScalarParameter, x, y)
    node.set_editor_property('parameter_name', name)
    node.set_editor_property('default_value', default)
    return node


def make_vector(mat, name, default, x, y):
    node = LIB.create_material_expression(
        mat, ue.MaterialExpressionVectorParameter, x, y)
    node.set_editor_property('parameter_name', name)
    node.set_editor_property('default_value', default)
    return node


def make_mul(mat, x, y):
    return LIB.create_material_expression(mat, ue.MaterialExpressionMultiply, x, y)


def connect(a, a_out, b, b_in):
    assert LIB.connect_material_expressions(a, a_out, b, b_in)


def build_galaxy_dome():
    # Additive unlit sky dome: black contributes nothing, so the dome can fade
    # smoothly from transparent (inside the atmosphere) to full deep space.
    mat = ensure_material('M_Cosm_GalaxyDome', ue.BlendMode.BLEND_ADDITIVE, True)
    tex = make_texture(mat, 'Texture', -820, -40)
    bright = make_scalar(mat, 'Brightness', 1.0, -820, 200)
    mul = make_mul(mat, -460, 40)
    connect(tex, '', mul, 'A')
    connect(bright, '', mul, 'B')
    assert LIB.connect_material_property(mul, '', ue.MaterialProperty.MP_EMISSIVE_COLOR)
    LIB.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log('SKY MATERIAL SAVED: M_Cosm_GalaxyDome')


def build_star_photosphere():
    # HDR emissive photosphere so the sun core tone-maps toward white and
    # blooms; Tint + Intensity let the star visual match the lighting colour.
    mat = ensure_material('M_Cosm_StarPhotosphere', ue.BlendMode.BLEND_OPAQUE, False)
    tex = make_texture(mat, 'Texture', -900, -80)
    tint = make_vector(mat, 'Tint', ue.LinearColor(1.0, 0.94, 0.84, 1.0), -900, 160)
    intensity = make_scalar(mat, 'Intensity', 8.0, -900, 400)
    mul_tint = make_mul(mat, -520, 0)
    connect(tex, '', mul_tint, 'A')
    connect(tint, '', mul_tint, 'B')
    mul_hdr = make_mul(mat, -260, 80)
    connect(mul_tint, '', mul_hdr, 'A')
    connect(intensity, '', mul_hdr, 'B')
    assert LIB.connect_material_property(mul_hdr, '', ue.MaterialProperty.MP_EMISSIVE_COLOR)
    LIB.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log('SKY MATERIAL SAVED: M_Cosm_StarPhotosphere')


build_galaxy_dome()
build_star_photosphere()
