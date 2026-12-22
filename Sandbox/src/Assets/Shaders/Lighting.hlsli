cbuffer Transform : register(b0)
{
    row_major float4x4 worldViewProjection;
    float4 worldX;
    float4 worldY;
    float4 worldZ;
};

struct DirectionalLight
{
    float4 toLight;
    float4 radiance;
};

// Layout shared with SceneLighting in IRenderer.h.
cbuffer Lighting : register(b2)
{
    float4 cameraView;
    uint lightCount;
    float3 padding;
    DirectionalLight lights[8];
};

float3 worldPosition(float3 p)
{
    return p.x * worldX.xyz + p.y * worldY.xyz + p.z * worldZ.xyz
        + float3(worldX.w, worldY.w, worldZ.w);
}

float3 worldNormal(float3 n)
{
    // Inverse transpose for orthogonal axes with independent (even negative) scales.
    float3 squaredScale = float3(dot(worldX.xyz, worldX.xyz),
                                dot(worldY.xyz, worldY.xyz),
                                dot(worldZ.xyz, worldZ.xyz));
    float3 weights = n / max(squaredScale, 1e-12);
    return weights.x * worldX.xyz + weights.y * worldY.xyz + weights.z * worldZ.xyz;
}

float3 unitVector(float3 v)
{
    return v * rsqrt(max(dot(v, v), 1e-12));
}

float3 toCamera(float3 position)
{
    return unitVector(cameraView.xyz - position * cameraView.w);
}
