"""UE Python commandlet. Rebuild the translucent, vertex-masked flight vapour."""
import unreal as ue

lib = ue.MaterialEditingLibrary
assets = ue.EditorAssetLibrary
folder = '/Game/Cosm/Materials/Flight'
name = 'M_Cosm_Vapor'
mat = assets.load_asset(folder + '/' + name) if assets.does_asset_exist(folder + '/' + name) else \
    ue.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, ue.Material, ue.MaterialFactoryNew())
lib.delete_all_material_expressions(mat)
mat.set_editor_property('blend_mode', ue.BlendMode.BLEND_TRANSLUCENT)
mat.set_editor_property('two_sided', True)
mat.set_editor_property('shading_model', ue.MaterialShadingModel.MSM_DEFAULT_LIT)

def node(cls, x, y):
    return lib.create_material_expression(mat, cls, x, y)

color = node(ue.MaterialExpressionVertexColor, -900, -120)
uv = node(ue.MaterialExpressionTextureCoordinate, -900, 120)
time = node(ue.MaterialExpressionTime, -900, 280)
noise = node(ue.MaterialExpressionCustom, -550, 100)
inputs = [('MaskAlpha', color, 'A'), ('PolarUV', uv, ''), ('ClockSec', time, '')]
slots = []
for key, _, _ in inputs:
    slot = ue.CustomInput()
    slot.set_editor_property('input_name', key)
    slots.append(slot)
noise.set_editor_property('inputs', slots)
noise.set_editor_property('output_type', ue.CustomMaterialOutputType.CMOT_FLOAT1)
noise.set_editor_property('code', """
// Periodic around the flow axis. Advect soft density variation downstream.
float a = PolarUV.x * 6.2831853;
float s = PolarUV.y - ClockSec * .85;
float2 uv = float2(PolarUV.x * 18., s * 5.);
uv += .55 * float2(sin(a*5. + s*7.), sin(a*7. - s*9.));
float density = 0.;
float weight = .56;
float period = 18.;
[unroll] for(int j=0; j<3; ++j) {
    float2 f = frac(uv);
    f = f*f*(3.-2.*f);
    float2 p = floor(uv);
    float x1 = fmod(p.x + period,period);
    float x2 = fmod(x1+1.,period);
    float4 h = float4(x1,x2,x1,x2)+float4(p.y,p.y,p.y+1.,p.y+1.)*71.;
    h = frac(h*.1031);
    h *= h+33.33;
    h = frac((h+h)*h);
    density += weight * lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y);
    uv *= 2.;
    period *= 2.;
    weight *= .5;
}
return saturate(MaskAlpha * smoothstep(.06, .82, density));
""")
for key, source, channel in inputs:
    assert lib.connect_material_expressions(source, channel, noise, key)
fade = node(ue.MaterialExpressionDepthFade, -230, 100)
fade.set_editor_property('fade_distance_default', 38.0)
assert lib.connect_material_expressions(noise, '', fade, 'Opacity')
assert lib.connect_material_property(fade, '', ue.MaterialProperty.MP_OPACITY)
assert lib.connect_material_property(color, '', ue.MaterialProperty.MP_BASE_COLOR)
# Keep the thin sheet readable against the planet even in a backlit chase view.
eye = node(ue.MaterialExpressionEyeAdaptation, -890, -450)
scatter = node(ue.MaterialExpressionCustom, -420, -420)
slot = ue.CustomInput()
slot.set_editor_property('input_name', 'Adapt')
scatter.set_editor_property('inputs', [slot])
scatter.set_editor_property('output_type', ue.CustomMaterialOutputType.CMOT_FLOAT3)
scatter.set_editor_property('code', 'return float3(.36,.42,.48) / max(Adapt, 0.00001);')
assert lib.connect_material_expressions(eye, '', scatter, 'Adapt')
assert lib.connect_material_property(scatter, '', ue.MaterialProperty.MP_EMISSIVE_COLOR)
lib.recompile_material(mat)
assert assets.save_loaded_asset(mat, False)
ue.log('MACH MATERIAL SAVED')
