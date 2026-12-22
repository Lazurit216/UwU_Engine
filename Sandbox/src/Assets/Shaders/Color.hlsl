cbuffer Material : register(b1)
{
    float4 baseColor;
}

#include "Lighting.hlsli"

Texture2D gDiffuseTexture : register(t0);
SamplerState gDiffuseSampler : register(s0);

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
    float3 NormalW : NORMAL;
    float3 Color : COLOR;
    float2 TexCoord : TEXCOORD;
};

VertexOut VS(VertexIn vin)
{
    VertexOut vout;
    vout.PosH = mul(float4(vin.PosL, 1.0f), worldViewProjection);
    vout.NormalW = worldNormal(vin.NormalL);
    vout.Color = vin.Color;
    vout.TexCoord = vin.TexCoord;
    return vout;
}

float4 PS(VertexOut pin) : SV_Target
{
    float4 diffuse = gDiffuseTexture.Sample(gDiffuseSampler, pin.TexCoord);
    float4 albedo = diffuse * float4(pin.Color, 1.0f) * baseColor;
    if (lightCount == 0) return albedo;
    float3 n = unitVector(pin.NormalW);
    float3 light = 0;
    for (uint i = 0; i < lightCount; ++i)
        light += lights[i].radiance.rgb * saturate(dot(n, lights[i].toLight.xyz));
    return float4(albedo.rgb * light, albedo.a);
}
