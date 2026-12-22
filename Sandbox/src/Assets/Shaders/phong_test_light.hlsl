cbuffer Material : register(b1)
{
    float4 baseColor;
    float specularStrength = 0.45f;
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
    float3 PosW : TEXCOORD1;
    float3 NormalW : NORMAL;
    float3 Color : COLOR;
    float2 TexCoord : TEXCOORD;
};

VertexOut VS(VertexIn vin)
{
    VertexOut vout;
    vout.PosH = mul(float4(vin.PosL, 1.0f), worldViewProjection);
    vout.PosW = worldPosition(vin.PosL);
    vout.NormalW = worldNormal(vin.NormalL);
    vout.Color = vin.Color;
    vout.TexCoord = vin.TexCoord;
    return vout;
}

float4 PS(VertexOut pin) : SV_Target
{
    float3 normal = unitVector(pin.NormalW);
    float3 viewDir = toCamera(pin.PosW);
    float4 texel = gDiffuseTexture.Sample(gDiffuseSampler, pin.TexCoord);
    float3 albedo = texel.rgb * pin.Color * baseColor.rgb;
    float3 lit = 0;
    for (uint i = 0; i < lightCount; ++i)
    {
        float3 l = lights[i].toLight.xyz;
        float diffuse = saturate(dot(normal, l));
        if (diffuse <= 0) continue;
        float3 halfDir = unitVector(l + viewDir);
        float specular = pow(saturate(dot(normal, halfDir)), 32.0f) * specularStrength;
        lit += lights[i].radiance.rgb * (albedo * diffuse + specular);
    }
    return float4(saturate(lit), texel.a * baseColor.a);
}
