#pragma once

namespace lume::platform::windows::wallpaper {

// One full-screen shader handles both effects with no particle buffers and
// only the 64-byte constant buffer. Motion is evaluated analytically per
// jittered depth layer, following the layered image-space approach used for
// real-time rain (Tatarchuk, SIGGRAPH 2006) and the streak/trail language of
// open-source rain-on-glass work (BigWings "Heartfelt", raindrop-fx).
// Snow follows photographic snowfall footage: wind-aligned capsule streaks,
// heavy-tailed sizes, growing near-lens gaussian flakes, speed-linked motion
// blur and local gust sheets. Rain reuses the wind, advected density fronts,
// depth layering and motion-blur model with slender high-speed streaks and
// translucent near-camera veils instead of round bokeh. No crystals, hard
// discs, glass beads or particle buffers.
inline constexpr char WeatherEffectShaderSource[] =
R"HLSL(cbuffer WeatherConstants : register(b0)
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

// Smooth dense/sparse fronts in the snow's own advected coordinates. Because
// it is sampled per cell it travels with the flakes instead of popping at the
// screen edge, giving drifting curtains and gaps like real snowfall.
float WeatherPatch(float2 home, float phase)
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

// Shared per-frame wind field, evaluated once per pixel in Snow()/Rain()
// and reused by every depth layer so adding closer bands costs no extra
// wind trigonometry. windMul maps |uWind| to gust/sway strength; slow phase
// wander keeps the rhythm from repeating like a short loop over long sessions.
SnowWindState ComputeWeatherWind(float t, float windMul)
{
    float w1 = 0.61;
    float w2 = 1.47;
    float g1 = 0.20 * windMul;
    float g2 = 0.08 * windMul;
    float a1 = t * w1 + 0.35 * sin(t * 0.041 + 0.8);
    float a2 = t * w2 + 0.6 + 0.25 * sin(t * 0.053 + 2.1);

    float w3 = 0.43;
    float w4 = 1.03;
    float b1 = 0.32 * windMul;
    float b2 = 0.11 * windMul;
    float c1 = t * w3 + 1.1 + 0.30 * sin(t * 0.037 + 0.4);
    float c2 = t * w4 + 0.4 + 0.20 * sin(t * 0.061 + 1.2);

    SnowWindState w;
    w.gust = 1.0 + g1 * sin(a1) + g2 * sin(a2);
    w.fallDispUnit = t - (g1 / w1) * cos(a1) - (g2 / w2) * cos(a2);
    w.lateralVel = b1 * sin(c1) + b2 * sin(c2);
    w.lateralDispUnit = -(b1 / w3) * cos(c1) - (b2 / w4) * cos(c2);
    return w;
}

// ---------------------------------------------------------------------------
// Snow
// ---------------------------------------------------------------------------

// One depth layer of photographic falling-snow streaks. The grid is aligned
// with the mean wind direction, while the shared gust integral moves the
// whole field sideways and breathes its fall speed. Each flake is a short
// capsule sheared into the instantaneous wind axis: brighter rounded head,
// softer trailing tail, slightly wavering sideways. Streaks stay crisp at
// every depth; heavy defocus is reserved for the closest approach layers.
void SnowStreakLayer(inout float4 acc, float2 p, float t,
                     float2 dir, float2 side,
                     float cellW, float cellH, float speed,
                     float widMin, float widMax, float lenMin, float lenMax,
                     float density, float peakAlpha, float swayMax, float seed,
                     SnowWindState wind, float windMul)
{
    float s = max(0.35, uSpeed);
    float gust = wind.gust;

    float2 grid = float2((dot(p, side) - speed * wind.lateralDispUnit) / cellW,
                         (dot(p, dir) - speed * wind.fallDispUnit) / cellH);
    float2 id = floor(grid);
    float2 f = frac(grid);
    float2 idSeed = id + float2(seed, seed * 0.731);

    float2 home = (id + 0.5) * float2(cellW, cellH);
    float patch = WeatherPatch(home, seed * 0.061);
    float dens = density * clamp(uIntensity, 0.4, 1.6) * lerp(0.30, 1.70, patch);
    if (Hash12(idSeed + float2(5.3, 9.1)) >= dens) return;

    float2 rnd = Hash22(idSeed + float2(2.7, 6.1));
    float szRaw = Hash12(idSeed + float2(12.9, 3.7));
    float br = Hash12(idSeed + float2(23.4, 8.2));
    // Heavier-tailed size distribution: mostly tiny crystals with occasional
    // larger aggregates instead of a uniform size spread within every band.
    float sz = lerp(szRaw * szRaw, szRaw * szRaw * szRaw, 0.30);

    float width = lerp(widMin, widMax, sz);

    // Wind shear plus gentle local eddies; neighbouring flakes drift at
    // slightly different angles instead of marching in lockstep.
    float swirl = sin(dot(home, float2(0.0037, 0.0029)) + seed * 1.7)
                * sin(dot(home, float2(-0.0053, 0.0041)) + seed * 0.9);
    float slope = wind.lateralVel / max(gust, 0.55) + 0.12 * windMul * swirl;
    float speedMag = sqrt(1.0 + slope * slope);
    float len = lerp(lenMin, lenMax, sz) * s * gust * speedMag;
    float halfW = width * 0.5;
    float halfLen = len * 0.5;
    float swayAmp = swayMax * lerp(0.30, 1.0, rnd.y) * windMul;
    float pad = uPixel.x * 1.1;

    // Cell-local gust patch: neighbouring cells rise and ease slightly out of
    // phase, so the field has travelling local gusts beyond the global breath.
    float gustPhase = dot(home, float2(0.0031, 0.0043)) + seed * 0.37;
    float gustAmp = lerp(1.0, 8.0, saturate((width - 0.45) / 6.5)) * windMul;

    float marginX = (halfW + swayAmp + abs(slope) * halfLen + pad) / cellW;
    float marginY = (halfLen + gustAmp + pad) / cellH;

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
    local.y -= gustAmp * sin(t * 0.73 + gustPhase);

    if (abs(local.x) > halfW + pad) return;
    if (abs(local.y) > halfLen + pad) return;

    // Rounded capsule along the flow axis; taper the intensity toward the
    // trailing end so the streak reads as motion blur rather than a dash icon.
    float capHalf = max(halfLen - halfW, 0.0);
    float dy = max(abs(local.y) - capHalf, 0.0);
    float dist = sqrt(local.x * local.x + dy * dy) - halfW;
)HLSL"
R"HLSL(    float u = saturate((local.y + halfLen) / max(len, 0.001));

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

// Flakes that visibly travel from far to near: born as tiny crisp specks
// high in the cell, they accelerate downward, grow and soften as they near the
// camera, then dissolve as out-of-focus bokeh before wrapping. Because the
// camera sees equal physical speeds as larger angular speeds up close, the
// approach path speeds up sharply during the final near-lens stretch.
void SnowApproachLayer(inout float4 acc, float2 p, float t,
                       float2 dir, float2 side,
                       float cellW, float cellH, float speed,
                       float density, float maxDia, float seed,
                       SnowWindState wind, float windMul)
{
    float s = max(0.35, uSpeed);
    float gust = wind.gust;

    float2 grid = float2((dot(p, side) - speed * wind.lateralDispUnit) / cellW,
                         (dot(p, dir) - speed * wind.fallDispUnit) / cellH);
    float2 id = floor(grid);
    float2 f = frac(grid);
    float2 idSeed = id + float2(seed, seed * 0.619);

    float2 home = (id + 0.5) * float2(cellW, cellH);
    float patch = WeatherPatch(home, seed * 0.071);
    float dens = density * clamp(uIntensity, 0.4, 1.6) * lerp(0.30, 1.70, patch);
    if (Hash12(idSeed + float2(5.7, 2.9)) >= dens) return;

    float phase = Hash12(idSeed + float2(8.3, 4.1));
    // A small fraction of cells are heavy aggregates: they fall a little
    // faster (higher terminal speed) than ordinary flakes in the same band.
    float bulk = pow(Hash12(idSeed + float2(18.6, 7.3)), 2.0);
    float sizeBias = lerp(0.93, 1.08, bulk);
    float rate = lerp(0.17, 0.24, Hash12(idSeed + float2(15.9, 3.3)))
               * sizeBias * lerp(0.94, 1.06, saturate((maxDia - 60.0) / 30.0));
    // Slow phase wander breaks exact per-cell cycle repetition over minutes.
    float slowPhase = 0.09 * sin(t * 0.043 + dot(home, float2(0.0023, 0.0019)) + seed);
    float u = frac(phase + t * rate + slowPhase);
    float fade = smoothstep(0.0, 0.08, u) * (1.0 - smoothstep(0.88, 1.0, u));
    if (fade <= 0.0) return;

    float grow = pow(u, 1.55);
    // Speed profile along the approach path: slow far speck that accelerates
    // strongly as it closes on the camera. This is the normalized integral of
    // (0.35 + 6.0 * u^4), so near pass speed is ~2.6x its lifetime average.
    float u2 = u * u;
    float u4 = u2 * u2;
    float u5 = u4 * u;
    float path = (0.35 * u + 1.2 * u5) / 1.55;
    float pathDeriv = (0.35 + 6.0 * u4) / 1.55;
    float br = Hash12(idSeed + float2(21.1, 9.7));
    float white = Hash12(idSeed + float2(17.9, 4.8));

    // Stays small for most of its journey, then balloons into a very close
    // near-lens smudge roughly twice the size of the old bokeh layer.
    float dia = lerp(2.0, maxDia, grow);
    float halfW = dia * 0.5;

    float yTop = -cellH * 0.5 + 14.0;
    float yBot = cellH * 0.5 - 122.0;
    float span = yBot - yTop;

    // True instantaneous screen velocity in the (dir, side) frame. Base wind
    // advection plus the accelerating local approach path; uSpeed is already
    // folded into t = tAnim * s, so multiply back only for physical blur cues.
    float vAlongA = speed * max(gust, 0.0) + span * rate * pathDeriv;
    float swirl = sin(dot(home, float2(0.0037, 0.0029)) + seed * 1.7)
                * sin(dot(home, float2(-0.0053, 0.0041)) + seed * 0.9);
    float effLateral = wind.lateralVel + 0.10 * windMul * swirl * max(gust, 0.55);
    float velSlope = (speed * effLateral) / max(vAlongA, 1.0);

    float2 rnd = Hash22(idSeed + float2(14.1, 4.3));
    float pad = uPixel.x * 2.0;
    // Keep room for the wide gaussian halo plus wind shear inside the cell.
    float marginX = 72.0 + abs(velSlope) * 112.0 + pad;
    float xC = lerp(-cellW * 0.5 + marginX, cellW * 0.5 - marginX, rnd.x);
    float yC = lerp(yTop, yBot, path);

    float2 local = float2((f.x - 0.5) * cellW - xC, (f.y - 0.5) * cellH - yC);
    // Local spatial gust: a slight buoyant surge travelling across cells.
    local.y -= (1.5 + 5.0 * grow) * windMul
             * sin(t * 0.61 + dot(home, float2(0.003, 0.004)) + seed);
    local.x -= velSlope * local.y;

    // Motion-blur stretch from actual speed (base wind + approach rush) and a
    // fixed virtual shutter: crisp mid-distance flakes become rods instead of
    // round dots, faster passes/sliders stretch them more, while large bokeh
    // remains mostly round because its diameter grows faster than the smear.
    float vSideA = speed * effLateral;
    float vMagP = s * sqrt(vAlongA * vAlongA + vSideA * vSideA);
    float elong = min(1.0 + vMagP * 0.075 / max(dia, 1.0), 3.4);
    float halfL = halfW * elong;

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
    // Parameter semantics: uSpeed scales the whole animation clock (advection,
    // gusts, flutter and approach growth together); uWind rotates the mean
    // direction and scales gust/sway strength; density still follows uIntensity.
    float s = max(0.35, uSpeed);
    float tAnim = t * s;
    float windMag = saturate(abs(uWind));
    float windMul = lerp(0.85, 1.35, windMag);

    // Mean direction from the Senxue wallpaper: falling down and to the
    // right, about 23 degrees off vertical. Individual gusts swing around it.
    float2 dir = normalize(float2(0.42 + uWind * 0.55, 1.0));
    float2 side = float2(dir.y, -dir.x);
    SnowWindState wind = ComputeWeatherWind(tAnim, windMul);
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);

    // Far -> near. Eight streak bands span from subpixel distant dust to
    // crisp large near-lens rods, followed by two growing approach pools.
    SnowStreakLayer(acc, p, tAnim, dir, side,  11.0,   26.0,  34.0,
                    0.45, 0.85, 1.0, 2.2, 0.95, 0.56, 0.35, 2.3, wind, windMul);
    SnowStreakLayer(acc, p, tAnim, dir, side,  15.0,   38.0,  52.0,
                    0.75, 1.35, 1.6, 3.4, 0.92, 0.66, 0.55, 7.1, wind, windMul);
    SnowStreakLayer(acc, p, tAnim, dir, side,  24.0,   64.0,  76.0,
                    1.00, 1.75, 2.8, 5.6, 0.88, 0.70, 0.85, 14.6, wind, windMul);
    SnowStreakLayer(acc, p, tAnim, dir, side,  38.0,  108.0, 105.0,
)HLSL"
R"HLSL(                    1.45, 2.55, 4.4, 8.8, 0.80, 0.72, 1.25, 23.8, wind, windMul);
    SnowStreakLayer(acc, p, tAnim, dir, side,  64.0,  188.0, 140.0,
                    2.05, 3.55, 6.4, 12.8, 0.68, 0.72, 1.80, 33.5, wind, windMul);
    SnowStreakLayer(acc, p, tAnim, dir, side, 115.0,  340.0, 178.0,
                    2.90, 5.00, 9.0, 18.0, 0.54, 0.68, 2.40, 45.1, wind, windMul);
    SnowStreakLayer(acc, p, tAnim, dir, side, 240.0,  700.0, 228.0,
                    4.60, 8.00, 13.5, 27.0, 0.40, 0.62, 3.20, 58.9, wind, windMul);
    SnowStreakLayer(acc, p, tAnim, dir, side, 420.0, 1200.0, 300.0,
                    7.50, 13.0, 20.0, 40.0, 0.30, 0.50, 4.00, 71.3, wind, windMul);
    // Hero close aggregates (rare, up to 90 DIP) and a more common medium
    // approach pool (up to 62 DIP) give a heavier-tailed near-flake size mix.
    SnowApproachLayer(acc, p, tAnim, dir, side, 390.0, 780.0, 125.0,
                      1.55, 90.0, 84.1, wind, windMul);
    SnowApproachLayer(acc, p, tAnim, dir, side, 420.0, 660.0, 118.0,
                      1.65, 62.0, 39.7, wind, windMul);
    return acc;
}

// ---------------------------------------------------------------------------
// Rain
// ---------------------------------------------------------------------------

// Slender high-speed rain streaks. Same cell/advection machinery as the snow
// bands, but the drops do not flutter: only a trace of turbulence survives.
// Each drop is a thin capsule with a nearly transparent tail and a brighter
// leading head; far layers build the diagonal rain curtain, near layers give
// longer translucent streaks with a wider motion blur.
void RainStreakLayer(inout float4 acc, float2 p, float t,
                     float2 dir, float2 side,
                     float cellW, float cellH, float speed,
                     float widMin, float widMax, float lenMin, float lenMax,
                     float density, float peakAlpha, float swayMax, float seed,
                     SnowWindState wind, float windMul)
{
    float s = max(0.35, uSpeed);
    float gust = wind.gust;

    float2 grid = float2((dot(p, side) - speed * wind.lateralDispUnit) / cellW,
                         (dot(p, dir) - speed * wind.fallDispUnit) / cellH);
    float2 id = floor(grid);
    float2 f = frac(grid);
    float2 idSeed = id + float2(seed, seed * 0.731);

    float2 home = (id + 0.5) * float2(cellW, cellH);
    // Shared sheet phase keeps rain curtains aligned across depth bands.
    float patch = WeatherPatch(home, 0.45 + seed * 0.004);
    float dens = density * clamp(uIntensity, 0.4, 1.6) * lerp(0.25, 1.75, patch);
    if (Hash12(idSeed + float2(5.3, 9.1)) >= dens) return;

    float2 rnd = Hash22(idSeed + float2(2.7, 6.1));
    float szRaw = Hash12(idSeed + float2(12.9, 3.7));
    float br = Hash12(idSeed + float2(23.4, 8.2));
    float white = Hash12(idSeed + float2(17.9, 4.8));
    // Heavy-tailed drop spectrum: mostly fine drizzle, rare thicker drops.
    float sz = lerp(szRaw * szRaw, szRaw * szRaw * szRaw, 0.45);

    float width = lerp(widMin, widMax, sz);

    float swirl = sin(dot(home, float2(0.0037, 0.0029)) + seed * 1.7)
                * sin(dot(home, float2(-0.0053, 0.0041)) + seed * 0.9);
    float slope = wind.lateralVel / max(gust, 0.55) + 0.05 * windMul * swirl;
    float speedMag = sqrt(1.0 + slope * slope);
    float len = min(lerp(lenMin, lenMax, sz) * s * gust * speedMag, cellH * 0.72);
    float halfW = width * 0.5;
    float halfLen = len * 0.5;

    // Rain does not oscillate like snow; only a small residual turbulence.
    float swayAmp = swayMax * lerp(0.35, 1.0, rnd.y) * windMul;
    float pad = uPixel.x * 1.1;

    float gustPhase = dot(home, float2(0.0031, 0.0043)) + seed * 0.37;
    float gustAmp = lerp(0.7, 4.5, saturate((width - 0.35) / 6.0)) * windMul;

    float marginX = (halfW + swayAmp + abs(slope) * halfLen + pad) / cellW;
    float marginY = (halfLen + gustAmp + pad) / cellH;
    float2 rnd2 = Hash22(idSeed + float2(14.1, 4.3));
    float2 center;
    center.x = (marginX < 0.46) ? lerp(marginX, 1.0 - marginX, rnd.x) : 0.5;
    center.y = (marginY < 0.46) ? lerp(marginY, 1.0 - marginY, rnd2.x) : 0.5;

    float2 local = float2((f.x - center.x) * cellW, (f.y - center.y) * cellH);
    float swayPhase = rnd.y * 6.2831853;
    float swayFreq = lerp(0.50, 1.20, rnd.x);
    local.x += sin(t * swayFreq + swayPhase) * swayAmp;
    local.x -= slope * local.y;
    local.y -= 0.6 * gustAmp * sin(t * 0.73 + gustPhase);

    if (abs(local.x) > halfW + pad) return;
    if (abs(local.y) > halfLen + pad) return;

    float capHalf = max(halfLen - halfW, 0.0);
    float dy = max(abs(local.y) - capHalf, 0.0);
    float dist = sqrt(local.x * local.x + dy * dy) - halfW;
    float u = saturate((local.y + halfLen) / max(len, 0.001)); // 0 tail, 1 head

    float aa = max(uPixel.x * 0.55, 0.12);
    float edge = aa * lerp(1.35, 1.0, u);
    float body = 1.0 - smoothstep(-edge, edge, dist);
    if (body <= 0.0) return;

    // Long vanishing tail, brighter rounded lower head.
    float taper = lerp(0.10, 1.0, smoothstep(0.0, 0.86, u));
    float hn = (u - 0.92) / 0.11;
    float head = 1.0 + 0.35 * exp(-hn * hn);
    float cover = saturate(width / max(uPixel.x * 0.9, 0.05));

    float3 coolCol = lerp(float3(0.50, 0.61, 0.74), float3(0.73, 0.81, 0.90), br);
    float3 warmCol = lerp(float3(0.62, 0.68, 0.74), float3(0.82, 0.84, 0.84), br);
    float3 color = lerp(coolCol, warmCol, smoothstep(0.82, 0.97, white));
    float bright = lerp(0.45, 1.0, br * br);
    float alpha = body * taper * head * cover * peakAlpha * bright * lerp(0.78, 1.0, sz);
    acc = Over(acc, color, alpha);
}

// Near-camera rain veil: starts as a tiny fast dash and expands into a long,
// low-opacity, strongly motion-stretched gaussian smear. Unlike snow it never
// becomes a round white bokeh ball: rain near the lens is a translucent veil.
void RainApproachLayer(inout float4 acc, float2 p, float t,
                       float2 dir, float2 side,
                       float cellW, float cellH, float speed,
                       float density, float maxWidth, float seed,
                       SnowWindState wind, float windMul)
{
    float s = max(0.35, uSpeed);
    float gust = wind.gust;

    float2 grid = float2((dot(p, side) - speed * wind.lateralDispUnit) / cellW,
                         (dot(p, dir) - speed * wind.fallDispUnit) / cellH);
    float2 id = floor(grid);
    float2 f = frac(grid);
    float2 idSeed = id + float2(seed, seed * 0.619);

    float2 home = (id + 0.5) * float2(cellW, cellH);
    float patch = WeatherPatch(home, 0.45 + seed * 0.004);
    float dens = density * clamp(uIntensity, 0.4, 1.6) * lerp(0.25, 1.75, patch);
    if (Hash12(idSeed + float2(5.7, 2.9)) >= dens) return;

    float phase = Hash12(idSeed + float2(8.3, 4.1));
    float bulk = pow(Hash12(idSeed + float2(18.6, 7.3)), 2.0);
    float rate = lerp(0.19, 0.27, Hash12(idSeed + float2(15.9, 3.3)))
               * lerp(0.93, 1.08, bulk);
    float slowPhase = 0.09 * sin(t * 0.043 + dot(home, float2(0.0023, 0.0019)) + seed);
    float u = frac(phase + t * rate + slowPhase);
    float fade = smoothstep(0.0, 0.08, u) * (1.0 - smoothstep(0.88, 1.0, u));
    if (fade <= 0.0) return;

    float grow = pow(u, 1.55);
    float u2 = u * u;
    float u4 = u2 * u2;
    float u5 = u4 * u;
    float path = (0.35 * u + 1.2 * u5) / 1.55;
    float pathDeriv = (0.35 + 6.0 * u4) / 1.55;
    float br = Hash12(idSeed + float2(21.1, 9.7));
    float white = Hash12(idSeed + float2(17.9, 4.8));

    float width = lerp(1.0, maxWidth, grow);
    float halfW = width * 0.5;

    float yTop = -cellH * 0.5 + 14.0;
    float yBot = cellH * 0.5 - 122.0;
    float span = yBot - yTop;

    float vAlongA = speed * max(gust, 0.0) + span * rate * pathDeriv;
    float swirl = sin(dot(home, float2(0.0037, 0.0029)) + seed * 1.7)
                * sin(dot(home, float2(-0.0053, 0.0041)) + seed * 0.9);
)HLSL"
R"HLSL(    float effLateral = wind.lateralVel + 0.05 * windMul * swirl * max(gust, 0.55);
    float velSlope = (speed * effLateral) / max(vAlongA, 1.0);

    float2 rnd = Hash22(idSeed + float2(14.1, 4.3));
    float pad = uPixel.x * 2.0;
    float marginX = 48.0 + abs(velSlope) * 110.0 + pad;
    float xC = lerp(-cellW * 0.5 + marginX, cellW * 0.5 - marginX, rnd.x);
    float yC = lerp(yTop, yBot, path);

    float2 local = float2((f.x - 0.5) * cellW - xC, (f.y - 0.5) * cellH - yC);
    local.y -= (1.0 + 4.0 * grow) * windMul
             * sin(t * 0.61 + dot(home, float2(0.003, 0.004)) + seed);
    local.x -= velSlope * local.y;

    // Physical motion blur: a fixed virtual shutter against the real screen
    // speed. Near rain is fast, so its blur is much longer than its width.
    float vSideA = speed * effLateral;
    float vMagP = s * sqrt(vAlongA * vAlongA + vSideA * vSideA);
    float elong = min(1.0 + vMagP * 0.095 / max(width, 1.0), 12.0);
    float halfL = halfW * elong;

    float2 q = local / float2(halfW, halfL);
    float rr = length(q);
    if (rr > 1.5) return;

    float blur = smoothstep(0.20, 0.78, u);
    float crisp = 1.0 - smoothstep(0.70, 1.02, rr);
    float gaussian = exp(-rr * rr * lerp(4.5, 2.4, blur));
    float body = lerp(crisp, gaussian, blur);

    float peak = lerp(0.42, 0.13, smoothstep(0.12, 0.78, u)) * lerp(0.70, 1.0, br);
    float alpha = body * peak * fade;

    float3 coolCol = lerp(float3(0.54, 0.64, 0.76), float3(0.76, 0.82, 0.90), br);
    float3 warmCol = lerp(float3(0.62, 0.68, 0.74), float3(0.82, 0.84, 0.85), br);
    float3 color = lerp(coolCol, warmCol, smoothstep(0.84, 0.97, white));
    color = lerp(color, float3(0.58, 0.66, 0.76), smoothstep(0.22, 0.80, u) * 0.55);
    acc = Over(acc, color, alpha);
}

float4 Rain(float2 p, float t)
{
    float s = max(0.35, uSpeed);
    float tAnim = t * s;
    float windMag = saturate(abs(uWind));
    float windMul = lerp(0.75, 1.40, windMag);

    // Rain hangs closer to vertical in calm air than the reference snow and
    // leans strongly with the wind control.
    float2 dir = normalize(float2(0.18 + uWind * 0.65, 1.0));
    float2 side = float2(dir.y, -dir.x);
    SnowWindState wind = ComputeWeatherWind(tAnim, windMul);
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);

    // Fine drizzle veil -> mid rain rods -> sparse long near streaks.
    RainStreakLayer(acc, p, tAnim, dir, side,  10.0,   28.0,  140.0,
                    0.35, 0.65, 5.0, 11.0, 1.30, 0.28, 0.12, 4.1, wind, windMul);
    RainStreakLayer(acc, p, tAnim, dir, side,  14.0,   42.0,  200.0,
                    0.50, 0.85, 8.0, 16.0, 1.20, 0.32, 0.18, 9.7, wind, windMul);
    RainStreakLayer(acc, p, tAnim, dir, side,  22.0,   68.0,  280.0,
                    0.70, 1.20, 12.0, 24.0, 1.05, 0.36, 0.25, 17.3, wind, windMul);
    RainStreakLayer(acc, p, tAnim, dir, side,  36.0,  110.0,  380.0,
                    0.95, 1.70, 18.0, 36.0, 0.95, 0.38, 0.35, 26.9, wind, windMul);
    RainStreakLayer(acc, p, tAnim, dir, side,  60.0,  190.0,  500.0,
                    1.30, 2.30, 26.0, 54.0, 0.78, 0.36, 0.45, 38.1, wind, windMul);
    RainStreakLayer(acc, p, tAnim, dir, side, 110.0,  340.0,  650.0,
                    1.80, 3.20, 38.0, 80.0, 0.56, 0.32, 0.55, 51.7, wind, windMul);
    RainStreakLayer(acc, p, tAnim, dir, side, 210.0,  650.0,  850.0,
                    2.60, 4.80, 56.0, 130.0, 0.40, 0.28, 0.65, 66.3, wind, windMul);
    RainApproachLayer(acc, p, tAnim, dir, side, 420.0, 700.0, 450.0,
                      0.80, 20.0, 84.1, wind, windMul);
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
