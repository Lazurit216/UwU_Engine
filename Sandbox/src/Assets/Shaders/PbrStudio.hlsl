cbuffer Transform : register(b0)
{
    row_major float4x4 worldViewProjection;
};

cbuffer Material : register(b1)
{
    float4 baseColor;
    float metallic = 0.0;
    float roughness = 0.4;
};

struct VertexOut
{
    float4 position : SV_POSITION;
    float3 normal : NORMAL;
};

VertexOut VS(float3 position : POSITION, float3 normal : NORMAL)
{
    VertexOut output;
    output.position = mul(float4(position, 1.0), worldViewProjection);
    // The grid uses uniformly scaled spheres and an orthographic camera.
    // Removing the projection scale from each column gives camera-space axes.
    float3x3 axes = transpose((float3x3)worldViewProjection);
    output.normal = float3(dot(normal, normalize(axes[0])),
                           dot(normal, normalize(axes[1])),
                           dot(normal, normalize(axes[2])));
    return output;
}

static const float PI = 3.14159265;
static const float3 view = float3(0, 0, -1);

float3 fresnel(float3 f0, float cosine)
{
    return f0 + (1.0 - f0) * pow(1.0 - saturate(cosine), 5.0);
}

float3 studioLight(float3 n, float3 l, float3 radiance, float3 diffuse, float3 f0, float r)
{
    float3 h = normalize(view + l);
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

float3 studioReflection(float3 direction, float r)
{
    // Approximate reflections of two studio panels with roughness-broadened lobes.
    float3 sky = lerp(float3(0.055, 0.038, 0.032), float3(0.27, 0.34, 0.45),
                      saturate(direction.y * 0.5 + 0.5));
    float spread = r * r;
    float warm = pow(saturate(dot(direction, normalize(float3(-0.65, 0.7, -0.3)))),
                     1.0 / (0.055 + spread));
    float cool = pow(saturate(dot(direction, normalize(float3(0.9, 0.16, 0.35)))),
                     1.0 / (0.022 + spread));
    return sky + warm * float3(4.0, 3.4, 2.8) * (0.055 / (0.055 + spread))
               + cool * float3(1.9, 2.8, 4.5) * (0.022 / (0.022 + spread));
}

float4 PS(VertexOut input) : SV_Target
{
    float3 n = normalize(input.normal);
    float m = saturate(metallic);
    float r = clamp(roughness, 0.08, 1.0);
    float3 diffuse = baseColor.rgb * (1.0 - m);
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor.rgb, m);
    float3 light = studioLight(n, normalize(float3(-0.55, 0.8, -0.85)),
                               float3(3.0, 2.7, 2.4), diffuse, f0, r);
    light += studioLight(n, normalize(float3(0.75, 0.1, -0.45)),
                         float3(0.55, 0.8, 1.3), diffuse, f0, r);
    light += diffuse * lerp(0.055, 0.20, n.y * 0.5 + 0.5);
    light += studioReflection(reflect(-view, n), r) * fresnel(f0, dot(n, view));
    float3 mapped = light / (1.0 + light);
    return float4(pow(saturate(mapped), 1.0 / 2.2), baseColor.a);
}
