// Procedural PBR detail for M_Cosm_Terrain_Blend.
// Inputs are assembled by the planet meshes: Tint = vertex colour (biome/relief
// tint), Planar/HeightMask = body-fixed position in metres (offset by whole
// 256 m periods per PQS chunk), Relief = (slope, altitude above sea).
// The shader is deliberately function-free so it can live in a UE Custom node.
float3 p = float3(Planar.xy, HeightMask.x);
float water = saturate(HeightMask.y);
float moon = saturate(-HeightMask.y);
float earth = 1.0 - max(water, moon);
float3 base = Tint.rgb;
float footprint = max(length(ddx(p)), length(ddy(p)));
// Coarse shells interpolate UV1..3 over hundreds of km: reject non-finite or
// huge footprints before smoothstep so the fade never becomes NaN.
if (!(footprint < 10.0))
{
    return float4(base, 0.8);
}
float fade = 1.0 - smoothstep(2.5, 10.0, footprint);
if (fade <= 0.0)
{
    return float4(base, 0.8);
}

// Four periodic 3D value-noise octaves. All lattice periods divide 256 m, so
// subtracting a whole 256 m multiple per chunk never changes the pattern.
float field = 0.0;
float vein = 0.0;
float grit = 0.0;
float dust = 0.0;
for (int oct = 0; oct < 4; ++oct)
{
    float scale = oct == 0 ? 32.0 : (oct == 1 ? 8.0 : (oct == 2 ? 2.0 : 0.25));
    int mask = oct == 0 ? 7 : (oct == 1 ? 31 : (oct == 2 ? 127 : 255));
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
    float n = acc * 2.0 - 1.0;
    if (oct == 0) { field = n; }
    else if (oct == 1) { vein = n; }
    else if (oct == 2) { grit = n; }
    else { dust = n; }
}

float cliffs = smoothstep(0.008, 0.14, Relief.x + 0.009 * vein);
float wet = earth * (1.0 - smoothstep(1.0, 20.0, Relief.y + 2.8 * field + vein));
float sand = earth * (1.0 - smoothstep(50.0, 300.0, Relief.y)) * (1.0 - cliffs);
float snow = earth * smoothstep(5400.0, 6550.0, Relief.y);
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
rough = lerp(rough, 0.27, water);
rough *= lerp(1.0, 0.90, snow);
return float4(lerp(base, max(colour, 0.0), fade), lerp(0.8, rough, fade));
