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


def expression(code, inputs, output, y):
    expr = LIB.create_material_expression(mat_global, ue.MaterialExpressionCustom, -420, y)
    expr.set_editor_property('code', code)
    expr.set_editor_property('output_type', output)
    slots = []
    for name in inputs:
        slot = ue.CustomInput()
        slot.set_editor_property('input_name', name)
        slots.append(slot)
    expr.set_editor_property('inputs', slots)
    for name, source in inputs.items():
        connect(source, '', expr, name)
    return expr


def shader(name):
    return Path(__file__).with_name(name + '.hlsl').read_text(encoding='utf-8')


def build_surface(cloud):
    global mat_global
    mat = ensure_material('M_Cosm_Clouds' if cloud else 'M_Cosm_Terrain_Blend')
    mat_global = mat
    inputs = {}
    for index, key in enumerate(('BodyXY', 'Planar', 'HeightMask', 'Relief')):
        if cloud and index in (1, 2):
            continue
        uv = LIB.create_material_expression(mat, ue.MaterialExpressionTextureCoordinate, -900, index * 150)
        uv.set_editor_property('coordinate_index', index)
        inputs[key] = uv
    for index, key in enumerate(('Weather', 'Phase', 'Wave')):
        param = LIB.create_material_expression(mat, ue.MaterialExpressionScalarParameter, -900, 640+index*160)
        param.set_editor_property('parameter_name', key)
        inputs[key] = param
    prop = ue.MaterialProperty
    sun = LIB.create_material_expression(mat, ue.MaterialExpressionVectorParameter, -900, 1210)
    sun.set_editor_property('parameter_name', 'Sun')
    inputs['Sun'] = sun
    code = shader('PlanetWeather')
    if cloud:
        mat.set_editor_property('two_sided', True)
        mat.set_editor_property('blend_mode', ue.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property('translucency_lighting_mode', ue.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        custom = expression(code + 'return float4(.78,.815,.86,cover*.86);', inputs,
                            ue.CustomMaterialOutputType.CMOT_FLOAT4, 0)
        light = expression("""
float3 dir = normalize(float3(BodyXY, Relief.x));
float mu = dot(dir,Sun.rgb);
float3 dusk = lerp(float3(1,.42,.20),float3(.95,.98,1),smoothstep(.0,.33,mu));
return dusk * smoothstep(-.055,.125,mu)*(.26+1.55*saturate(mu));
""", inputs, ue.CustomMaterialOutputType.CMOT_FLOAT3, 490)
        assert LIB.connect_material_property(light, '', prop.MP_EMISSIVE_COLOR)
        connect_mask(custom, 'a', prop.MP_OPACITY, -130, 180)
        connect_constant(.97, prop.MP_ROUGHNESS, -130, 340)
    else:
        code = '#define COSM_GROUND 1\n' + code + '\n#undef COSM_GROUND\n'
        inputs['Tint'] = LIB.create_material_expression(mat, ue.MaterialExpressionVertexColor, -900, -150)
        custom = expression(code + shader('PlanetTerrainPbr'), inputs, ue.CustomMaterialOutputType.CMOT_FLOAT4, 0)
        connect_mask(custom, 'a', prop.MP_ROUGHNESS, -130, 180)
        mat.set_editor_property('tangent_space_normal', False)
        normal = expression(shader('PlanetWaves'), inputs, ue.CustomMaterialOutputType.CMOT_FLOAT3, 480)
        assert LIB.connect_material_property(normal, '', prop.MP_NORMAL)
    connect_mask(custom, 'rgb', prop.MP_BASE_COLOR, -130, 0)
    LIB.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log('PLANET MATERIAL SAVED: ' + mat.get_name())


def build_foliage():
    global mat_global
    mat = ensure_material('M_Cosm_Foliage')
    mat_global = mat
    tint = LIB.create_material_expression(mat, ue.MaterialExpressionVertexColor, -500, 0)
    assert LIB.connect_material_property(tint, '', ue.MaterialProperty.MP_BASE_COLOR)
    sunlit = LIB.create_material_expression(mat, ue.MaterialExpressionScalarParameter, -520, 230)
    sunlit.set_editor_property('parameter_name', 'Sunlit')
    fill = expression('return Tint.rgb * saturate(Sunlit) * .52;', {
        'Tint': tint,
        'Sunlit': sunlit
    }, ue.CustomMaterialOutputType.CMOT_FLOAT3, 180)
    assert LIB.connect_material_property(fill, '', ue.MaterialProperty.MP_EMISSIVE_COLOR)
    connect_constant(.84, ue.MaterialProperty.MP_ROUGHNESS, -130, 380)
    LIB.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log('PLANET MATERIAL SAVED: ' + mat.get_name())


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
build_foliage()
build_surface(True)
build_surface(False)
build_ocean()
build_vertexcolor()
