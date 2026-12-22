#include "Lighting.hlsli"

cbuffer Material : register(b1)
{
    float4 baseColor;
    float metallic = 0.0;
    float roughness = 0.4;
};

struct VertexOut
{
    float4 position : SV_POSITION;
    float3 posW : TEXCOORD1;
    float3 normal : NORMAL;
};

VertexOut VS(float3 position : POSITION, float3 normal : NORMAL)
{
    VertexOut output;
    output.position = mul(float4(position, 1.0), worldViewProjection);
    output.posW = worldPosition(position);
    output.normal = worldNormal(normal);
    return output;
}

static const float PI = 3.14159265;

float3 fresnel(float3 f0, float cosine)
{
    return f0 + (1.0 - f0) * pow(1.0 - saturate(cosine), 5.0);
}

float3 directLight(float3 n, float3 view, float3 l, float3 radiance, float3 diffuse, float3 f0, float r)
{
    float3 h = unitVector(view + l);
    float nl = saturate(dot(n, l));
    float nv = saturate(dot(n, view));
    float nh = saturate(dot(n, h));
    float alpha = r * r;
    float a2 = alpha * alpha;
    float d = (1.0 - nh * nh) + nh * nh * a2;
    float distribution = a2 / (PI * d * d);
    // Height-correlated Smith visibility includes the Cook-Torrance denominator.
    float visibility = 0.5 / max(0.0001, nl * sqrt(nv * nv * (1.0 - a2) + a2)
                                      + nv * sqrt(nl * nl * (1.0 - a2) + a2));
    float3 f = fresnel(f0, dot(view, h));
    return radiance * nl * ((1.0 - f) * diffuse / PI + distribution * visibility * f);
}

float4 PS(VertexOut input) : SV_Target
{
    float3 n = unitVector(input.normal);
    float3 view = toCamera(input.posW);
    float m = saturate(metallic);
    float r = clamp(roughness, 0.08, 1.0);
    float3 diffuse = baseColor.rgb * (1.0 - m);
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor.rgb, m);
    float3 light = 0;
    for (uint i = 0; i < lightCount; ++i)
        light += directLight(n, view, lights[i].toLight.xyz, lights[i].radiance.rgb, diffuse, f0, r);
    float3 mapped = light / (1.0 + light);
    return float4(pow(saturate(mapped), 1.0 / 2.2), baseColor.a);
}
