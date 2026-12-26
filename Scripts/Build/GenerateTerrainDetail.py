"""Rebuild only the stock PQS material with the UE Python commandlet.

Run with -EnablePlugins=PythonScriptPlugin -run=pythonscript -script=<this file>.
The cooked game reads the material asset, never Python or loose shader files.
"""

import unreal as ue


# The component origin wraps every 8192 m. Integer lattice periods and ripple
# frequencies divide that span exactly on all three axes. There is no spherical
# texture projection and no dependence on the world origin or view direction.
DETAIL = """
struct FGround
{
    float4 corners(float3 p, float cells)
    {
        p = frac(p / cells) * cells;
        float4 q = p.x + float4(0, 1, 0, 1);
        float4 r = p.y + float4(0, 0, 1, 1);
        uint mask = (uint)cells - 1;
        uint4 h = ((uint4)q & mask) * 198491317u
                ^ ((uint4)r & mask) * 6542989u
                ^ ((uint)p.z & mask) * 357239u;
        h = (h ^ (h >> 13)) * 0x85ebca6bu;
        return (float4)(h >> 16) / 32768.0 - 1;
    }

    float noise(float3 p, float scale)
    {
        float3 v = p / scale;
        float3 d = frac(v);
        d = d*d*(3-2*d);
        float4 c = lerp(corners(floor(v), 8192/scale),
                        corners(floor(v) + float3(0,0,1), 8192/scale), d.z);
        float2 row = lerp(c.xz, c.yw, d.x);
        return lerp(row.x, row.y, d.y);
    }

    // An irregular ellipsoid per lattice cell. Keep its rim entirely
    // inside the cell so all planes cut a continuous 3D field.
    float2 scree(float3 p, float size, float footprint, float chip)
    {
        float3 v = p / size;
        float4 seed = corners(floor(v), 8192/size);
        float radius = 0.215 + 0.095*seed.w;
        float3 q = (frac(v) - 0.5 - seed.xyz*(0.45-radius*1.22)) / radius;
        q *= 1.17 + 0.17*seed.yzx;
        float dist = length(q) + 0.11*chip;
        float aa = clamp(footprint/(size*radius), 0.06, 0.19);
        float mask = 1-smoothstep(0.87-aa,0.87+aa,dist);
        float fleck = dot(q,float3(0.39,-0.28,0.47)) + 0.38*seed.w - 0.25*chip;
        float shade = max(0.26,1.02 + 0.81*fleck - 0.24*dist + 0.19*smoothstep(-0.05,0.25,fleck));
        float rim = 1-smoothstep(0.86,1.17,dist);
        return float2(mask,mask*shade - max(0,rim-mask)*0.115);
    }
};
FGround surface;
float3 p = float3(AxisX.x, AxisY.x, AxisZ.x) * 64 + float3(AxisX.y, AxisY.y, AxisZ.y);
float3 c = Tint.rgb;
float footprint = max(length(ddx(p)), length(ddy(p)));
if (footprint > 64 || c.b > 1.23 * c.r) return c;

float cover = surface.noise(p, 128) * (1 - smoothstep(10,64,footprint));
float brush=0, tuft=0, thicket=0, grit=0, grain=0, chips=0, fibre=0;
if (footprint < 16) brush = surface.noise(p,32)*(1-smoothstep(3,16,footprint));
if (footprint < 4) tuft = surface.noise(p,8)*(1-smoothstep(0.8,4,footprint));
if (footprint < 1) thicket = surface.noise(p,2)*(1-smoothstep(0.15,1,footprint));
if (footprint < 0.25) grit = surface.noise(p,0.5)*(1-smoothstep(0.04,0.25,footprint));
if (footprint < 0.03125) grain = surface.noise(p,0.0625)*(1-smoothstep(0.004,0.03125,footprint));
if (footprint < 0.0078125)
{
    float fade = 1-smoothstep(0.002,0.0078125,footprint);
    chips = surface.noise(p,0.015625)*fade;
    // An integer shear repeats at the same period and groups short blades.
    float3 strand = float3(p.x+3*p.y, p.y-2*p.z, p.z) + 0.009*grain;
    fibre = surface.noise(strand,0.03125)*fade;
}
float dune = smoothstep(0.04,0.35,(c.r-c.g)/max(0.01,c.r));
float ice = smoothstep(0.38,0.73,min(c.g,c.b));
float green = (1-dune)*smoothstep(0.09,0.46,(c.g-c.b)/max(0.01,c.g));
float ridge = sin(6.2831853 * dot(p,float3(1,2,-3)/16) + 3*tuft + 5*cover)
              * (1 - smoothstep(0.18,1.1,footprint));
float ripple = sin(6.2831853 * dot(p,float3(1,2,-3)*2) + 2*grit)
               * (1 - smoothstep(0.01,0.035,footprint));
float region = surface.noise(p,512);
float growth = 0.74*region + 0.64*cover + 0.53*brush + 0.66*tuft + 0.72*thicket + 1.23*grit
               + 0.90*grain + 0.48*chips + 0.28*fibre;
float edge = 0.09 + 0.26*saturate(footprint);
float turf = smoothstep(-edge,edge,growth+0.11);
float3 earth = lerp(c,float3(0.34,0.196,0.09),0.61);
float3 moss = c*float3(0.93,1.27,0.88);
float3 base = lerp(c,lerp(earth,moss,turf),green*(1-0.54*smoothstep(0.6,4,footprint)));
float light = 1.12 + 0.18*region + 0.18*cover + 0.16*brush + 0.28*tuft + 0.29*thicket
                + 0.28*grit + 0.35*grain + 0.36*chips + 0.36*fibre;
light += 0.74*green*turf*smoothstep(0.26,0.59,fibre+0.45*grain);
light += dune*(0.14*ridge + 0.11*ripple);
float2 stones=0;
if (footprint < 0.16) stones += surface.scree(p,1,footprint,grain)*(1-smoothstep(0.04,0.16,footprint));
if (footprint < 0.023) stones += surface.scree(p,0.125,footprint,chips)*(1-smoothstep(0.006,0.023,footprint));
if (footprint < 0.006) stones += surface.scree(p,0.03125,footprint,fibre)*(1-smoothstep(0.001,0.006,footprint));
stones *= 1 - 0.52*turf*green;
float3 rock = lerp(c,float3(0.42,0.35,0.262),0.72);
float3 color = base*max(0.38,light)*(1-saturate(stones.x)) + rock*stones.y;
return saturate(lerp(c,color,(1-0.84*ice)*(1-smoothstep(6,45,footprint))));
"""


def build():
    name, directory = "M_SurfaceDetail", "/Game/CosmTerrain"
    path = directory + "/" + name
    assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
    tools = ue.AssetToolsHelpers.get_asset_tools()
    graph = ue.MaterialEditingLibrary
    if assets.does_asset_exist(path):
        material = assets.load_asset(path)
        if not isinstance(material, ue.Material):
            raise ValueError("Expected a material at " + path)
        graph.delete_all_material_expressions(material)
    else:
        material = tools.create_asset(name, directory, ue.Material, ue.MaterialFactoryNew())
    # Match the two-sided shell base and emissive inputs. PQS builds its
    # winding policy from the shell before streaming any near material.
    material.set_editor_property("two_sided", True)
    custom = graph.create_material_expression(material, ue.MaterialExpressionCustom, -480, 0)
    custom.set_editor_property("description", "Body-fixed ground detail (m)")
    custom.set_editor_property("code", DETAIL)
    custom.set_editor_property("output_type", ue.CustomMaterialOutputType.CMOT_FLOAT3)
    nodes = {}
    for index, key in enumerate(("AxisX", "AxisY", "AxisZ"), 1):
        uv = graph.create_material_expression(material, ue.MaterialExpressionTextureCoordinate,
                                              -900, 200 * index - 400)
        uv.set_editor_property("coordinate_index", index)
        nodes[key] = uv
    nodes["Tint"] = graph.create_material_expression(material, ue.MaterialExpressionVertexColor, -900, 420)
    pins = []
    for key in nodes:
        pin = ue.CustomInput()
        pin.set_editor_property("input_name", key)
        pins.append(pin)
    custom.set_editor_property("inputs", pins)
    for key, node in nodes.items():
        if not graph.connect_material_expressions(node, "", custom, key):
            raise RuntimeError("Failed connection " + key)
    if not graph.connect_material_property(custom, "", ue.MaterialProperty.MP_BASE_COLOR):
        raise RuntimeError("Missing material output")
    if not graph.connect_material_property(custom, "", ue.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError("Missing emissive output")
    rough = graph.create_material_expression(material, ue.MaterialExpressionConstant, -240, 300)
    rough.set_editor_property("r", 0.86)
    graph.connect_material_property(rough, "", ue.MaterialProperty.MP_ROUGHNESS)
    graph.recompile_material(material)
    if not assets.save_loaded_asset(material, False):
        raise RuntimeError("Failed to save " + path)
    ue.log("CosmTerrain saved " + path)


build()
