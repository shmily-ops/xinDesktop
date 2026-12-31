#pragma once

namespace lume::platform::windows::wallpaper {

// One full-screen shader handles both effects with no particle buffers and
// only the 64-byte constant buffer. Motion is evaluated analytically per
// jittered depth layer, following the layered image-space approach used for
// real-time rain (Tatarchuk, SIGGRAPH 2006) and the streak/trail language of
// open-source rain-on-glass work (BigWings "Heartfelt", raindrop-fx).
// Snow uses depth-sorted layers: distant subpixel dust, a few crisp
// six-fold crystals in the focal band, and soft near-camera bokeh, which is
// how real snow reads to a camera instead of uniformly sized white discs.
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

// Six-fold stellar dendrite drawn from folded polar space. Only pixels very
// close to a crystal centre reach this function, so atan2 is not a full-screen
// cost. Coordinates are normalized so the main arms reach radius 1.
float SnowCrystal(float2 v, float aa)
{
    float r = length(v);
    if (r > 1.12) return 0.0;

    float a = atan2(v.y, v.x);
    float sector = 1.0471975512; // pi / 3
    a -= sector * floor(a / sector + 0.5);
    float x = r * cos(a);
    float y = abs(r * sin(a));

    // Tapered main arm with a rounded tip.
    float armWidth = lerp(0.082, 0.032, saturate(x));
    float dMain = length(float2(max(x - 1.0, 0.0), y)) - armWidth;

    // Hexagonal centre plate.
    float dPlate = max(abs(v.x) * 0.8660254 + abs(v.y) * 0.5, abs(v.y)) - 0.16;
    float d = min(dMain, dPlate);

    // Three pairs of side branches along each arm.
    float2 bdir = float2(0.5, 0.8660254);
    float2 p = float2(x, y) - float2(0.30, 0.0);
    float t = clamp(dot(p, bdir), 0.0, 0.30);
    d = min(d, length(p - bdir * t) - lerp(0.046, 0.022, t / 0.30));

    p = float2(x, y) - float2(0.53, 0.0);
    t = clamp(dot(p, bdir), 0.0, 0.22);
    d = min(d, length(p - bdir * t) - lerp(0.040, 0.020, t / 0.22));

    p = float2(x, y) - float2(0.73, 0.0);
    t = clamp(dot(p, bdir), 0.0, 0.13);
    d = min(d, length(p - bdir * t) - lerp(0.032, 0.018, t / 0.13));

    float edge = max(aa, 0.022);
    float strokes = 1.0 - smoothstep(-edge, edge, d);

    // A little out-of-focus bloom keeps thin arms visible on any background.
    float halo = exp(-r * r * 3.4) * 0.24 + exp(-r * r * 8.5) * 0.10;
    return saturate(strokes + halo * (0.55 + 0.45 * strokes));
}

float SnowSoft(float2 local, float radius, float px)
{
    float sigma = max(radius * 0.52, px * 0.62);
    float d2 = dot(local, local);
    float g = exp(-d2 * 1.15 / (sigma * sigma));
    // Energy compensation for flakes smaller than one physical pixel.
    return g * saturate(radius / (px * 0.9));
}

float SnowBokeh(float2 local, float radius, float px)
{
    float2 q = local / radius;
    float rr = length(q);
    float aa = px / max(radius, px);
    float disc = 1.0 - smoothstep(1.0 - aa * 1.35, 1.0 + aa * 0.9, rr);
    if (disc <= 0.0) return 0.0;
    // Defocused snow bokeh is a filled translucent disc with a slightly
    // brighter rim, not a hollow ring.
    float rim = smoothstep(0.55, 0.95, rr);
    float profile = 0.80 + 0.20 * rim;
    profile *= 0.94 + 0.06 * cos((q.x * 0.9 + q.y * 0.7) * 3.0);
    return disc * profile;
}

void SnowLayer(inout float4 acc, float2 p, float t,
               float cell, float rMin, float rMax, float fallSpeed,
               float density, float peakAlpha, float bokehChance,
               float crystalChance, float seed)
{
    float s = max(0.25, uSpeed);

    // Gusting horizontal advection. The integral keeps velocity continuous
    // and positive while varying between roughly 70% and 130% of base wind.
    float phase = seed * 1.73;
    float gust = t + 0.34 * sin(t * 0.43 + phase) + 0.13 * sin(t * 1.01 + phase * 1.9);
    float windDistance = uWind * fallSpeed * 0.95 * gust;
    float2 flow = float2(windDistance, fallSpeed * s * t);
    float2 q = (p - flow) / cell;
    float2 id = floor(q);
    float2 f = frac(q);
    float2 idSeed = id + float2(seed, seed * 0.618);

    // Threshold on a stable per-particle hash so density changes do not make
    // existing flakes wander to new locations.
    float presence = Hash12(idSeed + float2(17.3, 3.7));
    if (presence >= density) return;

    float2 rnd = Hash22(idSeed + float2(1.7, 8.3));
    float sizeR = Hash12(idSeed + float2(6.1, 2.9));
    float white = Hash12(idSeed + float2(11.7, 4.2));
    float pick = Hash12(idSeed + float2(31.2, 9.4));
    float2 turn = Hash22(idSeed + float2(23.1, 5.5));

    // Keep the particle 24% away from cell borders; this covers its radius,
)HLSL"
R"HLSL(    // sway and the longest crystal arm without clipping at cell edges.
    float2 center = 0.5 + (rnd - 0.5) * 0.48;
    float radius = lerp(rMin, rMax, sizeR * sizeR);

    float2 local = (f - center) * cell;
    float swayFreq = lerp(0.34, 0.76, rnd.x) * 6.2831853;
    float swayPhase = rnd.y * 6.2831853;
    float swayAmp = cell * lerp(0.032, 0.070, rnd.y) * (0.85 + 0.15 * abs(uWind));

    // Cheap bounding reject: most pixels in an occupied cell are nowhere
    // near the flake, so skip sway/rotation/crystal evaluation for them.
    float reach = radius * 1.16 + swayAmp * 1.45;
    if (dot(local, local) > reach * reach) return;

    float swayX = sin(t * swayFreq + swayPhase) +
                  0.35 * sin(t * swayFreq * 2.03 + swayPhase * 1.9);
    float swayY = sin(t * swayFreq * 0.83 + swayPhase * 2.3) * 0.35;
    local.x += swayX * swayAmp;
    local.y += swayY * swayAmp;

    float tumble = turn.x * 6.2831853 +
                   t * lerp(-1.35, 1.35, turn.y) * (0.35 + 0.65 * s);

    float alpha;
    if (pick < bokehChance)
    {
        alpha = SnowBokeh(local, radius, uPixel.x) * peakAlpha *
                lerp(0.55, 1.0, sizeR);
    }
    else if (pick < bokehChance + crystalChance && radius > 2.35)
    {
        float2 v = Rotate(local, tumble) / radius;
        float aa = max(uPixel.x * 0.9 / radius, 0.020);
        float crystal = SnowCrystal(v, aa);
        // Subtle tumbling glint without strobing.
        float glint = 0.82 + 0.18 * abs(cos(tumble * 0.7 + white * 6.2831));
        alpha = crystal * peakAlpha * lerp(0.85, 1.15, white) * glint;
    }
    else
    {
        alpha = SnowSoft(local, radius, uPixel.x) * peakAlpha *
                lerp(0.75, 1.05, sizeR);
    }

    // Cool shadows, neutral highlights; a touch of variation stops the field
    // from reading as a single flat white.
    float3 snowColor = lerp(float3(0.90, 0.95, 1.0), float3(1.0, 1.0, 1.0), white);
    acc = Over(acc, snowColor, alpha);
}

float4 Snow(float2 p, float t)
{
    float k = saturate((uIntensity - 0.4) / 1.2);
    float d = lerp(0.32, 1.0, k);
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);

    // Far -> near. Six depth bands: almost all real snow is tiny distant
    // specks; near-camera flakes are sparse, large and out of focus, and only
    // the focal band resolves into crystal silhouettes.
    SnowLayer(acc, p, t, 26.0, 0.55, 1.15, 20.0, 0.44 * d, 0.25, 0.0, 0.0, 3.1);
    SnowLayer(acc, p, t, 40.0, 1.00, 2.20, 34.0, 0.46 * d, 0.42, 0.0, 0.0, 11.7);
    SnowLayer(acc, p, t, 72.0, 2.20, 4.60, 52.0, 0.42 * d, 0.62, 0.0, 0.38, 27.4);
    SnowLayer(acc, p, t, 124.0, 4.00, 8.20, 78.0, 0.34 * d, 0.62, 0.32, 0.25, 41.3);
    SnowLayer(acc, p, t, 230.0, 9.00, 19.0, 110.0, 0.24 * d, 0.14, 1.0, 0.0, 58.9);
    SnowLayer(acc, p, t, 360.0, 17.0, 32.0, 140.0, 0.18 * d, 0.07, 1.0, 0.0, 73.2);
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
