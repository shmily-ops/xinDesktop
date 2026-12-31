#pragma once

namespace lume::platform::windows::wallpaper {

// One full-screen shader handles both effects with no particle buffers and
// only the 64-byte constant buffer. Motion is evaluated analytically per
// jittered depth layer, following the layered image-space approach used for
// real-time rain (Tatarchuk, SIGGRAPH 2006) and the streak/trail language of
// open-source rain-on-glass work (BigWings "Heartfelt", raindrop-fx).
// Snow follows photographic snowfall footage: depth-sorted wind-aligned streak
// layers (short motion-blurred capsules with a white head and fading tail) plus
// a few sparse out-of-focus near-camera ovals. No crystals or hard discs.
inline constexpr char WeatherEffectShaderSource[] = R"HLSL(
cbuffer WeatherConstants : register(b0)
{
    float2 uResolution; // visible extent in DIPs
    float2 uPixel;      // DIP size of one physical pixel
    float uTime;
    float uMode;        // 0 snow, 1 rain
    float uIntensity;   // 0.4 .. 1.6
    float uSpeed;       // 0.5 .. 1.8
    float uWind;        // -1 .. 1
    float uOpacity;     // fade-in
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

float ValueNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = Hash12(i);
    float b = Hash12(i + float2(1.0, 0.0));
    float c = Hash12(i + float2(0.0, 1.0));
    float d = Hash12(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float2 Rotate(float2 v, float angle)
{
    float s, c;
    sincos(angle, s, c);
    return float2(c * v.x - s * v.y, s * v.x + c * v.y);
}

// Accumulates premultiplied colour; PSMain scales the whole result by fade.
float4 Over(float4 dst, float3 color, float alpha)
{
    alpha = saturate(alpha);
    dst.rgb = color * alpha + dst.rgb * (1.0 - alpha);
    dst.a = alpha + dst.a * (1.0 - alpha);
    return dst;
}

// ---------------------------------------------------------------------------
// Snow
// ---------------------------------------------------------------------------

// Smooth dense/sparse fronts in the snow's own advected coordinates. Because
// it is sampled per cell it travels with the flakes instead of popping at the
// screen edge, giving drifting curtains and gaps like real snowfall.
float SnowPatch(float2 home, float phase)
{
    float v = 0.5
        + 0.29 * sin(home.x * 0.0063 + home.y * 0.0041 + phase)
        + 0.17 * sin(home.x * -0.0097 + home.y * 0.0074 + phase * 2.1 + 1.3)
        + 0.10 * sin(home.x * 0.0151 + home.y * -0.0123 + phase * 0.7 + 2.6);
    return saturate(v);
}

struct SnowWindState
{
    float gust;           // instantaneous multiplier on fall speed
    float fallDispUnit;   // integral of gust, divided by fall speed
    float lateralVel;     // cross-wind slope before division by gust
    float lateralDispUnit;// integral of lateral velocity, divided by fall speed
};

// Shared per-frame wind field, evaluated once in Snow() and reused by every
// depth layer so adding closer bands costs no extra wind trigonometry.
SnowWindState ComputeSnowWind(float t)
{
    float w1 = 0.61;
    float w2 = 1.47;
    float g1 = 0.20;
    float g2 = 0.08;
    float a1 = t * w1;
    float a2 = t * w2 + 0.6;

    float w3 = 0.43;
    float w4 = 1.03;
    float b1 = 0.32;
    float b2 = 0.11;
    float c1 = t * w3 + 1.1;
    float c2 = t * w4 + 0.4;

    SnowWindState w;
    w.gust = 1.0 + g1 * sin(a1) + g2 * sin(a2);
    w.fallDispUnit = t - (g1 / w1) * cos(a1) - (g2 / w2) * cos(a2);
    w.lateralVel = b1 * sin(c1) + b2 * sin(c2);
    w.lateralDispUnit = -(b1 / w3) * cos(c1) - (b2 / w4) * cos(c2);
    return w;
}

// One depth layer of photographic falling-snow streaks. The grid is aligned
// with the mean wind direction, while the shared gust integral moves the
// whole field sideways and breathes its fall speed. Each flake is a short
// capsule sheared into the instantaneous wind axis: brighter rounded head,
// softer trailing tail, slightly wavering sideways. Streaks stay crisp at
// every depth; heavy defocus is reserved for the closest approach layer.
void SnowStreakLayer(inout float4 acc, float2 p, float t,
                     float2 dir, float2 side,
                     float cellW, float cellH, float speed,
                     float widMin, float widMax, float lenMin, float lenMax,
                     float density, float peakAlpha, float swayMax, float seed,
                     SnowWindState wind)
{
    float s = max(0.35, uSpeed);
    float gust = wind.gust;

    float2 grid = float2((dot(p, side) - speed * s * wind.lateralDispUnit) / cellW,
                         (dot(p, dir) - speed * s * wind.fallDispUnit) / cellH);
    float2 id = floor(grid);
    float2 f = frac(grid);
    float2 idSeed = id + float2(seed, seed * 0.731);

    float2 home = (id + 0.5) * float2(cellW, cellH);
    float patch = SnowPatch(home, seed * 0.061);
    float dens = density * clamp(uIntensity, 0.4, 1.6) * lerp(0.30, 1.70, patch);
    if (Hash12(idSeed + float2(5.3, 9.1)) >= dens) return;

    float2 rnd = Hash22(idSeed + float2(2.7, 6.1));
    float szRaw = Hash12(idSeed + float2(12.9, 3.7));
    float br = Hash12(idSeed + float2(23.4, 8.2));
    float sz = szRaw * szRaw;

    float width = lerp(widMin, widMax, sz);
    float len = lerp(lenMin, lenMax, sz) * s * gust;
    float halfW = width * 0.5;
    float halfLen = len * 0.5;
    float swayAmp = swayMax * lerp(0.30, 1.0, rnd.y);
    float pad = uPixel.x * 1.1;

    // Wind shear plus gentle local eddies; neighbouring flakes drift at
    // slightly different angles instead of marching in lockstep.
    float slope = wind.lateralVel / max(gust, 0.55);
    float swirl = sin(dot(home, float2(0.0037, 0.0029)) + seed * 1.7)
                * sin(dot(home, float2(-0.0053, 0.0041)) + seed * 0.9);
    slope += 0.11 * swirl;

    float marginX = (halfW + swayAmp + abs(slope) * halfLen + pad) / cellW;
    float marginY = (halfLen + pad) / cellH;

    float2 rnd2 = Hash22(idSeed + float2(14.1, 4.3));
    float2 center;
    center.x = (marginX < 0.46) ? lerp(marginX, 1.0 - marginX, rnd.x) : 0.5;
    center.y = (marginY < 0.46) ? lerp(marginY, 1.0 - marginY, rnd2.x) : 0.5;

    float2 local = float2((f.x - center.x) * cellW, (f.y - center.y) * cellH);

    // Slow lateral flutter around the wind line.
    float swayPhase = rnd.y * 6.2831853;
    float swayFreq = lerp(0.45, 1.15, rnd.x);
    local.x += sin(t * swayFreq + swayPhase) * swayAmp +
               0.35 * sin(t * swayFreq * 1.83 + swayPhase * 1.7) * swayAmp;
    local.x -= slope * local.y;

    if (abs(local.x) > halfW + pad) return;
    if (abs(local.y) > halfLen + pad) return;

    // Rounded capsule along the flow axis; taper the intensity toward the
    // trailing end so the streak reads as motion blur rather than a dash icon.
    float capHalf = max(halfLen - halfW, 0.0);
    float dy = max(abs(local.y) - capHalf, 0.0);
    float dist = sqrt(local.x * local.x + dy * dy) - halfW;
    float u = saturate((local.y + halfLen) / max(len, 0.001));

    float aa = max(uPixel.x * 0.55, 0.12);
    float edge = aa * lerp(1.55, 1.0, u);
    float body = 1.0 - smoothstep(-edge, edge, dist);
    if (body <= 0.0) return;

    float taper = lerp(0.66, 1.0, smoothstep(0.02, 0.58, u));
    float cover = saturate(width / max(uPixel.x * 0.9, 0.05));
    // Most flakes are dim cool-grey; brighter ones approach soft off-white.
    // A minority catch warm ambient light, so the field is never one flat white.
    float white = Hash12(idSeed + float2(17.9, 4.8));
    float3 coolCol = lerp(float3(0.62, 0.71, 0.82), float3(0.85, 0.88, 0.92), br);
    float3 warmCol = lerp(float3(0.74, 0.76, 0.78), float3(0.91, 0.885, 0.84), br);
    float3 color = lerp(coolCol, warmCol, smoothstep(0.72, 0.95, white));
    float bright = lerp(0.50, 1.0, br * br);
    float alpha = body * taper * cover * peakAlpha * bright * lerp(0.80, 1.0, sz);
    acc = Over(acc, color, alpha);
}
)HLSL"
R"HLSL(
// Flakes that visibly travel from far to near: born as tiny crisp specks
// high in the cell, they accelerate downward, grow and soften as they near the
// camera, then dissolve as out-of-focus bokeh before wrapping. Because the
// camera sees equal physical speeds as larger angular speeds up close, the
// approach path speeds up sharply during the final near-lens stretch.
void SnowApproachLayer(inout float4 acc, float2 p, float t,
                       float2 dir, float2 side,
                       float cellW, float cellH, float speed,
                       float density, float seed, SnowWindState wind)
{
    float s = max(0.35, uSpeed);
    float gust = wind.gust;

    float2 grid = float2((dot(p, side) - speed * s * wind.lateralDispUnit) / cellW,
                         (dot(p, dir) - speed * s * wind.fallDispUnit) / cellH);
    float2 id = floor(grid);
    float2 f = frac(grid);
    float2 idSeed = id + float2(seed, seed * 0.619);

    float2 home = (id + 0.5) * float2(cellW, cellH);
    float patch = SnowPatch(home, seed * 0.071);
    float dens = density * clamp(uIntensity, 0.4, 1.6) * lerp(0.30, 1.70, patch);
    if (Hash12(idSeed + float2(5.7, 2.9)) >= dens) return;

    float phase = Hash12(idSeed + float2(8.3, 4.1));
    float rate = lerp(0.17, 0.24, Hash12(idSeed + float2(15.9, 3.3)));
    float u = frac(phase + t * rate);
    float fade = smoothstep(0.0, 0.08, u) * (1.0 - smoothstep(0.88, 1.0, u));
    if (fade <= 0.0) return;

    float grow = pow(u, 1.55);
    // Speed profile along the approach path: slow far speck that accelerates
    // strongly as it closes on the camera. This is the normalized integral of
    // (0.35 + 6.0 * u^4), so near pass speed is ~2.6x its lifetime average.
    float u2 = u * u;
    float u5 = u2 * u2 * u;
    float path = (0.35 * u + 1.2 * u5) / 1.55;
    float br = Hash12(idSeed + float2(21.1, 9.7));
    float white = Hash12(idSeed + float2(17.9, 4.8));

    // Stays small for most of its journey, then balloons into a very close
    // near-lens smudge roughly twice the size of the old bokeh layer.
    float dia = lerp(2.0, 84.0, grow);
    float halfW = dia * 0.5;
    float elong = lerp(1.02, 1.38, grow) * lerp(1.0, 1.12, clamp(s - 1.0, 0.0, 0.8));
    elong *= lerp(0.92, 1.12, saturate((gust - 0.70) * 1.6));
    float halfL = halfW * elong;

    float slope = wind.lateralVel / max(gust, 0.55);
    float swirl = sin(dot(home, float2(0.0037, 0.0029)) + seed * 1.7)
                * sin(dot(home, float2(-0.0053, 0.0041)) + seed * 0.9);
    slope += 0.08 * swirl;

    float2 rnd = Hash22(idSeed + float2(14.1, 4.3));
    float pad = uPixel.x * 2.0;
    // Keep room for the wider gaussian halo plus wind shear inside the cell.
    float marginX = 66.0 + abs(slope) * 100.0 + pad;
    float yTop = -cellH * 0.5 + 12.0;
    float yBot = cellH * 0.5 - 100.0;
    float xC = lerp(-cellW * 0.5 + marginX, cellW * 0.5 - marginX, rnd.x);
    float yC = lerp(yTop, yBot, path);

    float2 local = float2((f.x - 0.5) * cellW - xC, (f.y - 0.5) * cellH - yC);
    local.x -= slope * local.y;

    float2 q = local / float2(halfW, halfL);
    float rr = length(q);
    if (rr > 1.5) return;

    float blur = smoothstep(0.28, 0.78, u);
    float crisp = 1.0 - smoothstep(0.72, 1.02, rr);
    float gaussian = exp(-rr * rr * lerp(4.0, 2.2, blur));
    float body = lerp(crisp, gaussian, blur);

    float peak = lerp(0.74, 0.38, smoothstep(0.15, 0.82, u)) * lerp(0.68, 1.0, br);
    float alpha = body * peak * fade;

    float3 coolCol = lerp(float3(0.66, 0.73, 0.82), float3(0.86, 0.885, 0.915), br);
    float3 warmCol = lerp(float3(0.76, 0.78, 0.80), float3(0.91, 0.885, 0.84), br);
    float3 color = lerp(coolCol, warmCol, smoothstep(0.74, 0.95, white));
    // The closest smudges lean cool grey-blue, picking up fog and ambient sky.
    color = lerp(color, float3(0.66, 0.72, 0.80), smoothstep(0.25, 0.85, u) * 0.5);
    acc = Over(acc, color, alpha);
}

float4 Snow(float2 p, float t)
{
    // Mean direction from the Senxue wallpaper: falling down and to the
    // right, about 23 degrees off vertical. Individual gusts swing around it.
    float2 dir = normalize(float2(0.42 + uWind * 0.55, 1.0));
    float2 side = float2(dir.y, -dir.x);
    SnowWindState wind = ComputeSnowWind(t);
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);

    // Far -> near. Eight streak bands now span from subpixel distant dust to
    // large soft near-lens smears, followed by growing bokeh flakes.
    SnowStreakLayer(acc, p, t, dir, side,  11.0,   26.0,  34.0,
                    0.45, 0.85, 1.0, 2.2, 0.95, 0.56, 0.35, 2.3, wind);
    SnowStreakLayer(acc, p, t, dir, side,  15.0,   38.0,  52.0,
                    0.75, 1.35, 1.6, 3.4, 0.92, 0.66, 0.55, 7.1, wind);
    SnowStreakLayer(acc, p, t, dir, side,  24.0,   64.0,  76.0,
                    1.00, 1.75, 2.8, 5.6, 0.88, 0.70, 0.85, 14.6, wind);
    SnowStreakLayer(acc, p, t, dir, side,  38.0,  108.0, 105.0,
                    1.45, 2.55, 4.4, 8.8, 0.80, 0.72, 1.25, 23.8, wind);
    SnowStreakLayer(acc, p, t, dir, side,  64.0,  188.0, 140.0,
                    2.05, 3.55, 6.4, 12.8, 0.68, 0.72, 1.80, 33.5, wind);
    SnowStreakLayer(acc, p, t, dir, side, 115.0,  340.0, 178.0,
                    2.90, 5.00, 9.0, 18.0, 0.54, 0.68, 2.40, 45.1, wind);
    SnowStreakLayer(acc, p, t, dir, side, 240.0,  700.0, 228.0,
                    4.60, 8.00, 13.5, 27.0, 0.40, 0.62, 3.20, 58.9, wind);
    SnowStreakLayer(acc, p, t, dir, side, 420.0, 1200.0, 300.0,
                    7.50, 13.0, 20.0, 40.0, 0.30, 0.50, 4.00, 71.3, wind);
    SnowApproachLayer(acc, p, t, dir, side, 360.0, 720.0, 125.0, 1.55, 84.1, wind);
    SnowApproachLayer(acc, p, t, dir, side, 430.0, 690.0, 118.0, 1.30, 39.7, wind);
    return acc;
}

// ---------------------------------------------------------------------------
// Rain
// ---------------------------------------------------------------------------

// One depth layer of falling streaks in a rain-aligned coordinate frame.
// Each drop has a bright rounded head, a fading tail, a faint halo and
// per-drop oscillation in brightness along its length; near layers are
// rendered as defocused translucent veils instead of hard lines.
void RainStreakLayer(inout float4 acc, float2 p, float t, float2 dir, float2 side,
                     float cellW, float cellH, float speed,
                     float lenMin, float lenMax, float widMin, float widMax,
                     float density, float peakAlpha, float soft, float seed)
{
    float s = max(0.25, uSpeed);
    float2 pf = float2(dot(p, side), dot(p, dir));
    float2 q = float2(pf.x / cellW, (pf.y - speed * s * t) / cellH);
    float2 id = floor(q);
    float2 f = frac(q);
    float2 idSeed = id + float2(seed, seed * 0.71);

    if (Hash12(idSeed + float2(9.1, 4.3)) >= density) return;

    float2 rnd = Hash22(idSeed + float2(2.3, 7.7));
    float sz = Hash12(idSeed + float2(14.6, 3.1));
    float br = Hash12(idSeed + float2(21.3, 8.8));

    float len = min(lerp(lenMin, lenMax, sz), cellH * 0.70);
    float halfLen = len * 0.5;
    float halfNorm = halfLen / cellH;
    float cy = 0.5 + (rnd.y - 0.5) * max(1.0 - 2.0 * halfNorm - 0.08, 0.0);
    float cx = 0.5 + (rnd.x - 0.5) * 0.52;
    float2 local = float2((f.x - cx) * cellW, (f.y - cy) * cellH);
    float w = lerp(widMin, widMax, sz);
    float ax = abs(local.x);
    // Reject before evaluating length/profile work outside the streak column.
    if (ax > w * 4.2 + 2.5) return;
    float smoothS = clamp(local.y / max(halfLen, 0.001), -1.0, 1.0);
    float u = saturate((smoothS + 1.0) * 0.5); // 0 = tail, 1 = head
    float phase = br * 6.2831853;
    float alpha;

    if (soft > 0.5)
    {
        float sigma = w;
        float profile = exp(-(ax * ax) / (2.0 * sigma * sigma));
        float ends = smoothstep(-halfLen, -halfLen + len * 0.35, local.y) *
                     (1.0 - smoothstep(halfLen - len * 0.18, halfLen, local.y));
        float body = lerp(0.32, 1.0, u * u);
        alpha = profile * ends * body * lerp(0.45, 1.0, br) * peakAlpha;
    }
    else
    {
        float aa = max(uPixel.x * 0.65, 0.25);
        float outside = max(abs(local.y) - halfLen, 0.0);
        float dist = sqrt(outside * outside + ax * ax);
        float core = 1.0 - smoothstep(max(w - aa, 0.0), w + aa, dist);

        // Bright rounded head, long faded tail, light speckle from drop
        // oscillation while falling.
        float body = u * (0.35 + 0.65 * u);
        float hn = (smoothS - 0.86) / 0.16;
        float head = exp(-(hn * hn)) * 0.38;
        float speck = 0.82 + 0.18 * sin(smoothS * 11.0 + phase) *
                             sin(smoothS * 5.3 + phase * 1.7);
        float glowSigma = w * 3.2 + aa * 1.5;
        float glow = exp(-(dist * dist) / max(glowSigma * glowSigma, 0.01));

        float aCore = core * (body * 0.90 + head) * speck;
)HLSL"
R"HLSL(        float aGlow = glow * body * 0.12;
        alpha = saturate(aCore + aGlow) * lerp(0.55, 1.0, br) * peakAlpha;
    }
    float3 rainColor = lerp(float3(0.64, 0.76, 0.92), float3(0.87, 0.93, 1.0), br);
    acc = Over(acc, rainColor, alpha);
}

// Tiny beads of condensation clinging to the glass.
void GlassBeadLayer(inout float4 acc, float2 p, float cellX, float cellY,
                    float rMin, float rMax, float density, float seed)
{
    float2 q = p / float2(cellX, cellY);
    float2 id = floor(q);
    float2 f = frac(q);
    float2 idSeed = id + float2(seed, seed * 0.57);
    if (Hash12(idSeed + float2(5.1, 8.3)) >= density) return;

    float2 rnd = Hash22(idSeed + float2(1.9, 3.3));
    float sz = Hash12(idSeed + float2(7.4, 2.6));
    float2 center = 0.5 + (rnd - 0.5) * 0.62;
    float radius = lerp(rMin, rMax, sz * sz);
    float2 local = (f - center) * float2(cellX, cellY);
    float rr = length(local) / radius;
    if (rr > 1.35) return;

    float aa = max(uPixel.x / radius, 0.04) * 0.55;
    float body = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, rr);
    if (body <= 0.0) return;

    float cover = saturate(radius / (uPixel.x * 0.9));
    float2 n = local / radius;
    // Subpixel beads read as a soft bright dot; larger beads resolve into a
    // filled lens with a darker top meniscus, a bright lower crescent and a
    // sharp specular glint. Avoid a hollow ring at small sizes.
    float small = saturate((3.0 - radius) / 1.5);
    float rim = smoothstep(0.50, 0.95, rr);
    float topDark = rim * saturate(-n.y * 0.9);
    float bottomLight = rim * smoothstep(0.02, 0.85, n.y);
    float2 hl = n - float2(-0.26, -0.36);
    float glint = exp(-dot(hl, hl) * 16.0);
    float gaussian = exp(-rr * rr * 1.8);

    float lensDark = (body * 0.045 + topDark * 0.10) * (1.0 - small);
    float lensLight = (body * 0.15 + bottomLight * 0.30 + glint * 0.50) * (1.0 - small);
    float dotLight = gaussian * (0.38 + 0.16 * sz);
    acc = Over(acc, float3(0.02, 0.04, 0.08), lensDark * cover);
    acc = Over(acc, float3(0.86, 0.94, 1.0), (lensLight + dotLight * small) * cover);
}

float DropPathX(float yNorm, float baseX, float phase)
{
    float slideAt = saturate((yNorm - 0.12) / 0.76);
    return baseX + sin(slideAt * 9.0 + phase) * 4.0 +
           sin(slideAt * 21.0 + phase * 3.1) * 1.4;
}

// Larger drops that stick, release, and slide down the glass leaving a wet
// trail and occasional residual beads. No backdrop sampling: the lens reads
// through a translucent filled body, refracted lower crescent and specular
// highlights, avoiding the hollow-ring look of an outline-only drop.
void GlassDropLayer(inout float4 acc, float2 p, float t)
{
    float k = saturate((uIntensity - 0.4) / 1.2);
    float density = 0.24 * lerp(0.32, 1.0, k);
    float2 cell = float2(178.0, 330.0);
    float2 q = p / cell;
    float2 id = floor(q);
    float2 f = frac(q);
    float2 idSeed = id + float2(57.3, 23.1);
    if (Hash12(idSeed + float2(8.1, 5.9)) >= density) return;

    float2 rnd = Hash22(idSeed + float2(3.7, 9.1));
    float sz = Hash12(idSeed + float2(12.8, 2.4));
    float br = Hash12(idSeed + float2(18.6, 7.2));
    float phase = br * 6.2831853;

    float radius = lerp(5.0, 9.6, sz);
    float s = max(0.25, uSpeed);
    float baseX = (0.5 + (rnd.x - 0.5) * 0.44) * cell.x;
    float lx = f.x * cell.x;
    float ly = f.y * cell.y;
    if (abs(lx - baseX) > radius * 1.5 + 16.0) return;

    float period = lerp(7.5, 13.5, br) / max(0.35, s);
    float cycle = frac(t / period + rnd.y);

    // Stick for just over half the cycle, then release and accelerate.
    float slideT = smoothstep(0.52, 0.96, cycle);
    float edgeFade = smoothstep(0.0, 0.05, cycle) * (1.0 - smoothstep(0.93, 1.0, cycle));

    float yHead = lerp(0.12, 0.88, slideT) * cell.y;
    float yNorm = ly / cell.y;

    // Smooth wet trail above the drop, following the same path function.
    if (ly < yHead - radius * 0.2)
    {
        float pathX = DropPathX(yNorm, baseX, phase);
        float dx = lx - pathX;
        float behind = yHead - ly;
        float sigma = radius * (0.26 + 0.14 * exp(-behind / (cell.y * 0.22)));
        float trail = exp(-(dx * dx) / (2.0 * sigma * sigma));
        trail *= exp(-behind / (cell.y * 0.38));
        trail *= smoothstep(0.0, 14.0, behind) * smoothstep(0.0, 22.0, ly);

        if (trail > 0.002)
        {
            float wet = trail * edgeFade;
            acc = Over(acc, float3(0.04, 0.07, 0.11), wet * 0.045);
            acc = Over(acc, float3(0.78, 0.88, 1.0), wet * (0.085 + 0.04 * br));
        }

        // Sparse leftover beads instead of a regularly segmented trail.
        float spacing = 27.0;
        float beadRow = floor(ly / spacing);
        float beadRand = Hash12(float2(beadRow, id.x * 7.1 + id.y * 3.3));
        if (beadRand < 0.55)
        {
            float beadY = (beadRow + 0.5) * spacing;
            if (beadY > 12.0 && beadY < yHead - 8.0)
            {
                float beadR = lerp(1.05, 2.30, Hash12(float2(beadRow + 3.1, id.x * 1.9 + id.y * 0.7)));
                float bx = DropPathX(beadY / cell.y, baseX, phase);
                float2 bd = float2(lx - bx, ly - beadY);
                float bdot = exp(-dot(bd, bd) / (beadR * beadR * 0.62));
                float beadFade = exp(-(yHead - beadY) / (cell.y * 0.48)) * edgeFade;
                acc = Over(acc, float3(0.02, 0.04, 0.08), bdot * 0.045 * beadFade);
                acc = Over(acc, float3(0.88, 0.95, 1.0), bdot * 0.36 * beadFade);
            }
        }
    }

    // Drop head: rounded bottom, slightly tapered top merging into the trail.
    float2 d = float2(lx - DropPathX(yHead / cell.y, baseX, phase), ly - yHead);
    float ry = d.y < 0.0 ? radius * 1.45 : radius * 1.08;
    float taper = d.y < 0.0 ? lerp(1.0, 0.62, saturate(-d.y / (radius * 1.45))) : 1.0;
    float rr = length(float2(d.x / (radius * taper), d.y / ry));
    float aaN = max(uPixel.x / radius, 0.04) * 0.8;
)HLSL"
R"HLSL(    float body = 1.0 - smoothstep(1.0 - aaN, 1.0 + aaN, rr);
    if (body > 0.0)
    {
        float2 dn = float2(d.x / (radius * taper), d.y / ry);
        float rim = smoothstep(0.45, 0.93, rr) * body;
        float upper = smoothstep(0.10, 0.95, -dn.y);
        float lower = smoothstep(0.0, 0.88, dn.y);
        float cover = edgeFade;

        // Filled translucent lens: absorbed body, dark upper meniscus and a
        // broad bright refracting crescent at the bottom.
        acc = Over(acc, float3(0.03, 0.06, 0.10), body * 0.055 * cover);
        acc = Over(acc, float3(0.02, 0.04, 0.07), body * upper * (0.055 + rim * 0.09) * cover);
        acc = Over(acc, float3(0.80, 0.90, 1.0),
                   (body * 0.10 + body * lower * 0.12 + rim * lower * 0.24) * cover);

        float2 hl = d - float2(-radius * 0.30, -radius * 0.42);
        float hg = exp(-dot(hl, hl) / max(radius * radius * 0.05, 0.2));
        acc = Over(acc, float3(0.96, 0.99, 1.0), hg * 0.66 * cover);

        float2 hl2 = d - float2(radius * 0.28, radius * 0.50);
        float hg2 = exp(-dot(hl2, hl2) / max(radius * radius * 0.014, 0.15));
        acc = Over(acc, float3(0.92, 0.97, 1.0), hg2 * 0.24 * cover);
    }
}

float4 Rain(float2 p, float t)
{
    float k = saturate((uIntensity - 0.4) / 1.2);
    float d = lerp(0.32, 1.0, k);
    float2 dir = normalize(float2(uWind * 0.50, 1.0));
    float2 side = float2(dir.y, -dir.x);
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);

    // Far drizzle -> mid sheets -> near streaks -> defocused near veil.
    RainStreakLayer(acc, p, t, dir, side, 30.0, 64.0, 650.0,
                    7.0, 16.0, 0.38, 0.68, 0.50 * d, 0.22, 0.0, 5.3);
    RainStreakLayer(acc, p, t, dir, side, 56.0, 120.0, 900.0,
                    16.0, 34.0, 0.50, 0.95, 0.46 * d, 0.30, 0.0, 14.1);
    RainStreakLayer(acc, p, t, dir, side, 96.0, 205.0, 1200.0,
                    30.0, 64.0, 0.70, 1.35, 0.40 * d, 0.36, 0.0, 29.7);
    RainStreakLayer(acc, p, t, dir, side, 170.0, 340.0, 1650.0,
                    54.0, 110.0, 1.00, 2.00, 0.30 * d, 0.30, 0.0, 43.9);
    RainStreakLayer(acc, p, t, dir, side, 310.0, 450.0, 2100.0,
                    110.0, 260.0, 3.50, 7.50, 0.22 * d, 0.085, 1.0, 61.2);

    // Very light drifting rain sheets: narrow, tall, low-alpha noise curtains.
    float s = max(0.25, uSpeed);
    float2 q = float2(dot(p, side), dot(p, dir));
    float2 uv = q * float2(0.0030, 0.00072) + float2(3.1, -t * s * 0.13);
    float n = ValueNoise(uv) * 0.62 + ValueNoise(uv * float2(2.1, 2.7) + float2(11.7, t * s * 0.21)) * 0.38;
    float veil = smoothstep(0.36, 0.80, n) * (0.010 + 0.026 * k);
    acc = Over(acc, float3(0.78, 0.86, 1.0), veil);

    // Foreground: condensation beads and sliding drops on the glass.
    GlassBeadLayer(acc, p, 44.0, 50.0, 0.75, 2.35, 0.28 * d, 7.7);
    GlassBeadLayer(acc, p, 118.0, 104.0, 2.20, 4.80, 0.09 * d, 19.3);
    GlassDropLayer(acc, p, t);
    return acc;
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
