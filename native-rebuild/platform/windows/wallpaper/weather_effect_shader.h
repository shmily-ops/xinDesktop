#pragma once

namespace lume::platform::windows::wallpaper {

// One full-screen shader handles both effects. Particle motion is evaluated
// from time and per-cell hashes in the shader, so the CPU uploads only the
// 64-byte constant buffer and never touches particle arrays or textures.
inline constexpr char WeatherEffectShaderSource[] = R"HLSL(
cbuffer WeatherConstants : register(b0)
{
    float2 uResolution; // visible extent in DIPs
    float2 uPixel;      // DIP size of one physical pixel
    float uTime;
    float uMode;        // 0 snow, 1 rain
    float uIntensity;
    float uSpeed;
    float uWind;
    float uOpacity;
    float2 uPad;

    float4 uColor;      // reserved for future palette work
};

struct VSOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    VSOutput o;
    float2 pos = float2((vertexId == 2) ? 3.0 : -1.0,
                        (vertexId == 1) ? 3.0 : -1.0);
    o.position = float4(pos, 0.0, 1.0);
    o.uv = float2((pos.x + 1.0) * 0.5, (1.0 - pos.y) * 0.5);
    return o;
}

float Hash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float2 Hash22(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.xx + p3.yz) * p3.zy);
}

float4 Composite(float4 dst, float3 color, float amount)
{
    amount = saturate(amount);
    dst.rgb = dst.rgb * (1.0 - amount) + color * amount;
    dst.a = dst.a * (1.0 - amount) + amount;
    return dst;
}

float Decay(float x)
{
    x = saturate(x);
    return x * x * (3.0 - 2.0 * x);
}

float4 Snow(float2 p, float t)
{
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    float3 snowColor = float3(0.93, 0.96, 1.0);
    float intensity = saturate(0.45 + 0.55 * uIntensity);
    for (int i = 0; i < 3; ++i)
    {
        float fi = float(i);
        float layer = fi / 2.0;
        float cell = lerp(58.0, 170.0, layer);
        float fall = lerp(34.0, 102.0, layer) * max(0.25, uSpeed);
        float drift = lerp(0.55, 1.0, layer);
        float2 velocity = float2(uWind * fall * 0.55 * drift, fall);
        float2 q = (p - velocity * t) / cell;
        float2 id = floor(q);
        float2 f = frac(q);
        float layerSeed = 3.17 + fi * 13.37;
        float2 idSeed = id + float2(layerSeed, layerSeed * 0.73);
        float2 rnd = Hash22(idSeed);
        float presence = Hash12(idSeed + float2(17.3, 3.7));
        float density = lerp(0.86, 0.52, layer) * intensity;
        if (presence < density)
        {
            float2 center = lerp(float2(0.24, 0.24), float2(0.76, 0.76), rnd);
            float swift = Hash12(idSeed + float2(5.1, 9.2));
            center.x += sin(t * (0.65 + swift * 1.15) + swift * 6.2831 + rnd.x * 3.7) *
                        lerp(0.020, 0.050, layer);
            center.y += sin(t * (0.48 + rnd.y * 0.7) + rnd.x * 5.1) * 0.014;
            float2 local = (f - center) * cell;
            float radius = lerp(1.35, 5.4, layer) * lerp(0.72, 1.35, swift);
            float falloff = max(uPixel.x * 1.25, radius * 0.42);
            float shape = saturate((radius - length(local)) / falloff);
            float body = Decay(shape);
            float angle = atan2(local.y, local.x);
            float star = 0.80 + 0.20 * cos(6.0 * angle + swift * 6.2831);
            float starWeight = smoothstep(1.5, 2.0, fi);
            float amount = body * lerp(0.32, 0.74, layer) * lerp(0.72, 1.12, swift);
            amount *= lerp(1.0, star, starWeight) * smoothstep(0.0, 0.12, body);
            result = Composite(result, snowColor, amount);
        }
    }
    return result;
}

float4 Rain(float2 p, float t)
{
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    float2 windDir = normalize(float2(uWind * 0.42, 1.0));
    float2 sideDir = float2(-windDir.y, windDir.x);
    float intensity = saturate(0.35 + 0.65 * uIntensity);
    for (int i = 0; i < 3; ++i)
    {
        float fi = float(i);
        float layer = fi / 2.0;
        float cellW = lerp(78.0, 190.0, layer);
        float cellH = lerp(132.0, 280.0, layer);
        float fall = lerp(720.0, 1500.0, layer) * max(0.25, uSpeed);
        float2 q = (p - windDir * (fall * t)) / float2(cellW, cellH);
        float2 id = floor(q);
        float2 f = frac(q);
        float layerSeed = 7.91 + fi * 19.17;
        float2 idSeed = id + float2(layerSeed, layerSeed * 0.61);
        float2 rnd = Hash22(idSeed);
        float presence = Hash12(idSeed + float2(13.1, 5.7));
        float density = lerp(0.88, 0.58, layer) * intensity;
        if (presence < density)
        {
            float2 center = lerp(float2(0.30, 0.30), float2(0.70, 0.70), rnd);
            float streakLength = lerp(24.0, 84.0, layer) *
                                 lerp(0.75, 1.22, Hash12(idSeed + float2(4.2, 8.8)));
            streakLength = min(streakLength, cellH * 0.34);
            float width = lerp(0.65, 1.65, layer) *
                          lerp(0.82, 1.20, Hash12(idSeed + float2(1.3, 5.4)));
            float2 local = (f - center) * float2(cellW, cellH);
            float along = dot(local, windDir);
            float across = dot(local, sideDir);
            float halfLen = streakLength * 0.5;
            float outside = max(abs(along) - halfLen, 0.0);
            float dist = sqrt(outside * outside + across * across);
            float aa = max(uPixel.x * 1.1, 0.55);
            float core = Decay(saturate((width * 0.5 + aa - dist) / aa));
            float glowWidth = width * 2.4 + aa * 2.0;
            float glow = saturate(1.0 - dist / glowWidth);
            glow = glow * glow * 0.22;
            float taper = Decay(saturate(1.0 - abs(along) / max(halfLen, 1.0)));
            float amount = (core * 0.58 + glow * 0.16) * taper * lerp(0.28, 0.60, layer);
            amount *= saturate(0.72 + 0.28 * uIntensity);
            float3 rainColor = lerp(float3(0.70, 0.83, 0.98), float3(0.86, 0.93, 1.0), layer);
            result = Composite(result, rainColor, amount);
        }
    }

    // Screen-fixed glass droplets. The overlay cannot sample the video behind
    // it, so the droplet is built from a soft dark rim and a tight specular
    // highlight, which reads as glass over bright and dark scenes alike.
    float2 dropCell = float2(190.0, 260.0);
    float2 dq = p / dropCell;
    float2 did = floor(dq);
    float2 df = frac(dq);
    float2 dr = Hash22(did + float2(29.7, 11.3));
    float dr3 = Hash12(did + float2(4.9, 19.1));
    float dropDensity = 0.42 * saturate(0.65 + 0.35 * uIntensity);
    if (dr3 < dropDensity)
    {
        float period = lerp(5.5, 10.0, dr.x);
        float cycle = frac(t / period + dr.y);
        float edgeFade = smoothstep(0.0, 0.12, cycle) * (1.0 - smoothstep(0.88, 1.0, cycle));
        float2 center = float2(lerp(0.24, 0.76, dr.x), lerp(0.16, 0.84, cycle)) * dropCell;
        float2 local = df * dropCell - center;
        local.x -= sin(cycle * 5.5 + dr.y * 6.2831) * 2.2;
        float dropRadius = lerp(4.2, 7.4, dr3 / max(dropDensity, 0.001));
        float2 stretched = float2(local.x / dropRadius, local.y / (dropRadius * 1.62));
        float rr = length(stretched);
        float body = Decay(saturate((1.0 - rr) / 0.30));
        float rim = smoothstep(0.62, 0.96, rr) * body;
        float dark = body * 0.075 * edgeFade;
        result = Composite(result, float3(0.03, 0.07, 0.12), dark);
        float2 hlPos = local - float2(-dropRadius * 0.30, -dropRadius * 0.52);
        float hl = exp(-dot(hlPos, hlPos) / max(dropRadius * dropRadius * 0.075, 0.01));
        float hi = (hl * 0.58 + rim * 0.12) * edgeFade;
        result = Composite(result, float3(0.90, 0.96, 1.0), hi);
    }
    return result;
}

float4 PSMain(VSOutput input) : SV_Target
{
    float2 p = input.uv * uResolution;
    float4 outColor = (uMode < 0.5) ? Snow(p, uTime) : Rain(p, uTime);
    outColor *= saturate(uOpacity);
    return outColor;
}
)HLSL";

}  // namespace lume::platform::windows::wallpaper
