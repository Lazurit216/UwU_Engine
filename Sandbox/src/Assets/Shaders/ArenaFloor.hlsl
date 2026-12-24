cbuffer Material : register(b1)
{
    float4 baseColor;
}

#include "Lighting.hlsli"

struct VertexIn
{
    float3 PosL : POSITION;
    float3 NormalL : NORMAL;
    float3 Color : COLOR;
    float2 TexCoord : TEXCOORD;
};

struct VertexOut
{
    float4 PosH : SV_POSITION;
    float2 Floor : TEXCOORD;
};

VertexOut VS(VertexIn vin)
{
    VertexOut v;
    v.PosH = mul(float4(vin.PosL, 1), worldViewProjection);
    v.Floor = worldPosition(vin.PosL).xz;
    return v;
}

float band(float distance, float width, float aa)
{
    return 1 - smoothstep(width - aa, width + aa, abs(distance));
}

float4 PS(VertexOut pin) : SV_Target
{
    float2 p = pin.Floor;
    float r = length(p);
    float aa = max(fwidth(r), 0.001);
    float2 tile = abs(frac(p * 0.5 + 0.5) - 0.5) * 2;
    float seam = band(min(tile.x, tile.y), 0.012, aa);
    float3 surface = lerp(float3(0.23, 0.32, 0.36), float3(0.11, 0.17, 0.22), saturate(r / 11));
    surface *= 1 - 0.22 * seam;
    surface *= 0.56 + 0.44 * smoothstep(0.1, 0.95, r);
    float angle = atan2(p.y, p.x);
    float dash = smoothstep(0.02, 0.16, cos(48 * angle));
    float thin = band(r - 1.65, 0.025, aa) + band(r - 9.55, 0.035, aa);
    float thick = band(r - 1.82, 0.045, aa) + band(r - 9.85, 0.13, aa);
    surface = lerp(surface, float3(0.95, 0.67, 0.24), saturate(thin + thick * dash));
    surface += float3(0.14, 0.26, 0.31) * band(r - 5.7, 0.018, aa);
    surface = lerp(surface, float3(0.075, 0.11, 0.15), smoothstep(10.2, 10.4, r));
    return float4(surface * baseColor.rgb, 1);
}
