"""Rebuild the instanced, unlit RCS plume in Unreal Editor."""
import unreal as ue

lib = ue.MaterialEditingLibrary
assets = ue.EditorAssetLibrary
folder = "/Game/Cosm/Materials/Flight"
name = "M_Cosm_RcsJet"
path = folder + "/" + name
mat = assets.load_asset(path) if assets.does_asset_exist(path) else ue.AssetToolsHelpers.get_asset_tools().create_asset(
    name, folder, ue.Material, ue.MaterialFactoryNew())
lib.delete_all_material_expressions(mat)
mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_OPAQUE)
mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
lib.set_base_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)


def node(kind, x, y):
    return lib.create_material_expression(mat, kind, x, y)


color = node(ue.MaterialExpressionVectorParameter, -780, -260)
color.set_editor_property("parameter_name", "Color")
color.set_editor_property("default_value", ue.LinearColor(.2, .7, 1., 1.))
gain = node(ue.MaterialExpressionMultiply, -400, -260)
gain.set_editor_property("const_b", 0.55)
assert lib.connect_material_expressions(color, "", gain, "A")
assert lib.connect_material_property(gain, "", ue.MaterialProperty.MP_EMISSIVE_COLOR)
lib.recompile_material(mat)
assert assets.save_loaded_asset(mat, False)
ue.log("RCS MATERIAL SAVED")
