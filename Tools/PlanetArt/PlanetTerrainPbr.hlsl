// Procedural PBR detail for M_Cosm_Terrain_Blend.
// UV0 and UV3.x hold the unit radius. UV1 and UV2.x are body metres
// modulo a common 4096 m chunk offset. UV2.y is water/regolith, UV3.y slope.
float3 p = float3(Planar.xy, HeightMask.x);
float water = smoothstep(.32,.68,HeightMask.y);
float moon = saturate(-HeightMask.y);
float earth = 1.0 - max(water, moon);
float slope = Relief.y;
float3 base = Tint.rgb;
float ice = smoothstep(.23,.59,min(base.r,min(base.g,base.b)));
float liquid = water*(1-ice);
float canopy = earth*smoothstep(.006,.075,base.g-base.r);
float shelf = smoothstep(.038,.19,base.g);
float3 sea = lerp(float3(.004,.021,.052),float3(.035,.19,.195),shelf);
base = lerp(base, lerp(sea,base,.28), liquid);
base *= 1-.29*cover;
float roughBase = lerp(lerp(.79,.88,canopy),.17,liquid);
roughBase = lerp(roughBase,.48,ice);
float footprint = max(length(ddx(p)), length(ddy(p)));
if (!(footprint < 36.0)) { return float4(base,roughBase); }
float fade = 1.0-smoothstep(8,36,footprint);
float field = 0.0;
float vein = 0.0;
float grit = 0.0;
float dust = 0.0;
[loop] for (int oct = 0; oct < 4; ++oct)
{
    float scale = oct==0 ? 64 : (oct==1 ? 16 : (oct==2 ? 4 : 1));
    // Finer octaves have zero contribution beyond this projected size.
    if (footprint >= .95 * scale) break;
    int mask = (int)(4096/scale)-1;
    float3 coord = p / scale;
    int3 ci = int3(floor(coord));
    float3 ct = frac(coord);
    ct = ct * ct * (3.0 - 2.0 * ct);
    float acc = 0.0;
    for (int dz = 0; dz < 2; ++dz)
    {
        for (int dy = 0; dy < 2; ++dy)
        {
            for (int dx = 0; dx < 2; ++dx)
            {
                int3 c = (ci + int3(dx, dy, dz)) & mask;
                uint h = (uint(c.x) * 1597334677u) ^ (uint(c.y) * 3812015801u) ^ (uint(c.z) * 2798796415u);
                h = (h ^ (h >> 16u)) * 2246822519u;
                h = (h ^ (h >> 13u)) * 3266489917u;
                float v = float((h ^ (h >> 16u)) & 65535u) / 65535.0;
                float w = (dx == 1 ? ct.x : 1.0 - ct.x)
                    * (dy == 1 ? ct.y : 1.0 - ct.y)
                    * (dz == 1 ? ct.z : 1.0 - ct.z);
                acc += v * w;
            }
        }
    }
    float n = (acc * 2.0 - 1.0)*(1-smoothstep(.28,.95,footprint/scale));
    if (oct == 0) { field = n; }
    else if (oct == 1) { vein = n; }
    else if (oct == 2) { grit = n; }
    else { dust = n; }
}

float cliffs = smoothstep(.008,.14,slope+.009*vein);
float wet = saturate(4*water*(1-water));
float sand = earth*(1-cliffs)*(1-canopy);
float snow = ice;
float strataLine = pow(saturate(1.0 - abs(vein + 0.44 * field + 0.18 * grit)), 8.0);
float detail = 0.145 * field + 0.155 * vein + 0.14 * grit + 0.11 * dust;

float3 stone = float3(1.09, 1.02, 0.90);
float3 soil = lerp(base, base * stone, saturate(0.42 + 0.48 * field) * cliffs);
soil *= 1.0 + detail * (1.0 - 0.65 * snow) - strataLine * (0.06 + 0.22 * cliffs);
soil *= 1.0 - wet * 0.19;
soil += sand * float3(0.037, 0.021, 0.006) * (vein + grit);
float3 lunar = base * (1.0 + detail * 1.32 - strataLine * (0.13 + 0.16 * cliffs));
lunar *= lerp(float3(0.84, 0.90, 1.01), float3(1.14, 1.07, 0.98), saturate(0.52 + field + grit * 0.24));
float3 colour = lerp(soil, lunar, moon);
colour = lerp(colour, base * (1.0 + 0.035 * vein), water);

float rough = lerp(0.86 - 0.18 * cliffs + 0.055 * grit, 0.93 + 0.04 * grit, moon);
rough = lerp(rough, 0.39, wet);
rough = lerp(rough, .145+.055*vein, liquid);
rough *= lerp(1.0, 0.90, snow);
return float4(lerp(base, max(colour, 0.0), fade), lerp(roughBase, rough, fade));
