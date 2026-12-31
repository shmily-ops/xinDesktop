#pragma once

#include "liquid-glass.h"
#include "material-definition.h"

namespace lume_materials {

// IceGlass v3: independent HLSL implementation of a physically shaped glass
// lens. The geometry SDF and studio controls stay on the native Lume/Ice
// pipeline; the optical core is rebuilt around one height-field bevel:
//   SDF -> cubic bevel height -> normal -> refraction / Fresnel / specular.
// References for the public optical model: webgl-apple-liquid-glass (MIT),
// liquid-glass-lab (Apache-2.0), shayann07/liquidglass (Apache-2.0) and
// chrisbanes/haze (Apache-2.0). No source code is copied from those projects.
constexpr char kIceGlassV3PixelShader[] = R"(Texture2D desktopTexture : register(t0);
SamplerState linearClamp : register(s0);
cbuffer GlassConstants : register(b0) {
  float2 surfaceOrigin;
  float2 surfaceSize;
  float2 outputOrigin;
  float2 outputSize;
  float2 lensOrigin;
  float2 lensSize;
  float4 effect;
  float2 sampleBoundsMin;
  float2 sampleBoundsMax;
  float4 interaction;
  float4 motion;
  float4 readability;
  float4 optical;
  float4 cornerHorizontal;
  float4 cornerVertical;
  float4 contourInfo;
  float4 contourPoints[128];
  float4 glassControl;
  float4 tintControl;
  float4 blurControl;
  float4 glareControl;
  float4 glareControl2;
  float4 edgeControl;
  float4 edgeControl2;
  float4 shadowControl;
};
static const float PI = 3.14159265358979;
static const float kReferenceHeight = 1080.0;
static const float kSilhouetteBlend = 0.001 * kReferenceHeight;
float2 sampleUv(float2 samplePoint) {
  float2 minimum = (sampleBoundsMin - outputOrigin) / outputSize;
  float2 maximum = (sampleBoundsMax - outputOrigin) / outputSize;
  return clamp((samplePoint - outputOrigin) / outputSize, minimum, maximum);
}
float3 tapKnown(float2 samplePoint, float3 fallback, float level) {
  float4 tap = desktopTexture.SampleLevel(linearClamp, sampleUv(samplePoint), level);
  return lerp(fallback, tap.rgb / max(tap.a, 0.0001), saturate(tap.a));
}
// Liquid glass keeps a readable backdrop: one mip level (texel width = one
// sigma) plus a 5-tap cross at that level. This stays cheap like v3's
// original path, but uses sigma = radius/3 rather than a coarse mip tied to
// radius, so the wallpaper detail is not flattened into a milky slab.
float3 softBackground(float2 samplePoint, float3 fallback, float radius) {
  [branch] if (radius <= 1.5) {
    const float centre = 0.978265 * 0.978265;
    const float side = 0.978265 * 0.010868;
    float3 sum = tapKnown(samplePoint, fallback, 0.0) * centre;
    sum += tapKnown(samplePoint + float2(1.0, 0.0), fallback, 0.0) * side;
    sum += tapKnown(samplePoint - float2(1.0, 0.0), fallback, 0.0) * side;
    sum += tapKnown(samplePoint + float2(0.0, 1.0), fallback, 0.0) * side;
    sum += tapKnown(samplePoint - float2(0.0, 1.0), fallback, 0.0) * side;
    return sum / (centre + 4.0 * side);
  }
  float sigma = max(radius / 3.0, 0.5);
  float level = max(log2(sigma), 0.0);
  float stepPx = max(sigma, 0.6);
  float3 sum = tapKnown(samplePoint, fallback, level) * 0.40;
  sum += tapKnown(samplePoint + float2(stepPx, 0.0), fallback, level) * 0.15;
  sum += tapKnown(samplePoint - float2(stepPx, 0.0), fallback, level) * 0.15;
  sum += tapKnown(samplePoint + float2(0.0, stepPx), fallback, level) * 0.15;
  sum += tapKnown(samplePoint - float2(0.0, stepPx), fallback, level) * 0.15;
  return sum;
}
float3 gradeBackground(float3 colour) {
  float luma = dot(colour, float3(0.2126, 0.7152, 0.0722));
  return saturate(lerp(float3(luma, luma, luma), colour, 1.08));
}
float2 transitionPosition(float t, float4 k) {
  return float2(k.x * (6.0 * t - 3.0 * t * t) + k.y * t * t * t, k.z * t * t * t);
}
float2 transitionTangent(float t, float4 k) {
  return float2(6.0 * k.x * (1.0 - t) + 3.0 * k.y * t * t, 3.0 * k.z * t * t);
}
)" R"(
float2 transitionDistance(float2 p, float4 k) {
  float2 endPoint = float2(3.0 * k.x + k.y, k.z);
  float low = 0.0;
  float high = 1.0;
  float t = 0.0;
  float best = 1e30;
  float2 previous = float2(0.0, 0.0);
  for (int i = 0; i < 8; i++) {
    float start = float(i) / 8.0;
    float2 nextPoint = transitionPosition(start + 0.125, k);
    float2 edge = nextPoint - previous;
    float along = saturate(dot(p - previous, edge) / max(dot(edge, edge), 1e-12));
    float2 delta = p - lerp(previous, nextPoint, along);
    float squared = dot(delta, delta);
    if (squared < best) {
      best = squared;
      t = start + along / 8.0;
      low = max(0.0, start - 0.125);
      high = min(1.0, start + 0.25);
    }
    previous = nextPoint;
  }
  [loop] for (int j = 0; j < 10; j++) {
    float2 offset = transitionPosition(t, k) - p;
    float2 tangent = transitionTangent(t, k);
    float f = dot(offset, tangent);
    if (f > 0.0) high = t; else low = t;
    float2 second = float2(-6.0 * k.x + 6.0 * k.y * t, 6.0 * k.z * t);
    float derivative = dot(tangent, tangent) + dot(offset, second);
    float next = t - f / max(derivative, 0.00000001);
    if (abs(next - t) < 0.0000005) break;
    if (next <= low || next >= high || derivative <= 0.0) next = 0.5 * (low + high);
    t = next;
  }
  float2 away = p - transitionPosition(t, k);
  float2 direction = transitionTangent(t, k);
  float2 result = float2(dot(away, away), dot(away, float2(direction.y, -direction.x)));
  if (dot(p, p) < result.x) result = float2(dot(p, p), -p.y);
  float2 endOffset = p - endPoint;
  if (dot(endOffset, endOffset) < result.x) result = float2(dot(endOffset, endOffset), dot(endOffset, float2(k.z, -k.y)));
  return result;
}
float continuousRoundedRectSDF(float2 p, float2 halfSize, float radius) {
  p = abs(p);
  if (radius < 0.0000001) {
    float2 d = p - halfSize;
    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));
  }
  p /= radius;
  halfSize /= radius;
  float4 top = cornerHorizontal;
  float4 side = cornerVertical;
  float2 start = max(halfSize - float2(1.0, 1.0) - float2(top.w, side.w), float2(0.0, 0.0));
  float2 topOffset = p - float2(clamp(p.x, 0.0, start.x), halfSize.y);
  float2 nearest = float2(dot(topOffset, topOffset), topOffset.y);
  float2 sideOffset = p - float2(halfSize.x, clamp(p.y, 0.0, start.y));
  if (dot(sideOffset, sideOffset) < nearest.x) nearest = float2(dot(sideOffset, sideOffset), sideOffset.x);
  float2 radial = p - (halfSize - float2(1.0, 1.0));
  float2 sideNormal = float2(1.0, 0.0);
  float2 topNormal = float2(0.0, 1.0);
  if (side.z > 0.0) sideNormal = normalize(float2(side.y, side.z));
  if (top.z > 0.0) topNormal = normalize(float2(top.z, top.y));
  float2 circlePoint = radial / max(length(radial), 0.0000001);
  if (dot(radial, sideNormal + topNormal) <= 0.0) circlePoint = dot(radial, sideNormal) >= dot(radial, topNormal) ? sideNormal : topNormal;
  else if (sideNormal.x * radial.y - sideNormal.y * radial.x < 0.0) circlePoint = sideNormal;
  else if (radial.x * topNormal.y - radial.y * topNormal.x < 0.0) circlePoint = topNormal;
  else if (dot(radial, radial) < 0.000000000001) circlePoint = sideNormal;
  float2 circleOffset = radial - circlePoint;
  float2 circleCandidate = float2(dot(circleOffset, circleOffset), dot(circleOffset, circlePoint));
  if (circleCandidate.x < nearest.x) nearest = circleCandidate;
  if (top.z > 0.0) {
    float2 query = float2(p.x - start.x, halfSize.y - p.y);
    float2 extent = float2(3.0 * top.x + top.y, top.z);
    float2 boxOffset = max(max(-query, query - extent), float2(0.0, 0.0));
    [branch] if (dot(boxOffset, boxOffset) < nearest.x) {
      float2 candidate = transitionDistance(query, top);
      if (candidate.x < nearest.x) nearest = candidate;
    }
  }
  if (side.z > 0.0) {
    float2 query = float2(p.y - start.y, halfSize.x - p.x);
    float2 extent = float2(3.0 * side.x + side.y, side.z);
    float2 boxOffset = max(max(-query, query - extent), float2(0.0, 0.0));
    [branch] if (dot(boxOffset, boxOffset) < nearest.x) {
      float2 candidate = transitionDistance(query, side);
      if (candidate.x < nearest.x) nearest = candidate;
    }
  }
  return sqrt(max(nearest.x, 0.0)) * (nearest.y < 0.0 ? -1.0 : 1.0) * radius;
}
)" R"(
float roundedBoxDistance(float2 p, float2 halfSize, float radius) {
  float2 d = abs(p) - halfSize + radius;
  return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - radius;
}
float islandDistance(float2 p, float2 size, float shoulder, float radius) {
  float bounds = max(max(-p.x, p.x - size.x), max(-p.y, p.y - size.y));
  if (p.y < shoulder)
    return max(bounds, shoulder - length(float2(min(p.x, size.x - p.x), p.y - shoulder)));
  if (p.y > size.y - radius) {
    if (p.x < shoulder + radius) return max(bounds, length(p - float2(shoulder + radius, size.y - radius)) - radius);
    if (p.x > size.x - shoulder - radius) return max(bounds, length(p - float2(size.x - shoulder - radius, size.y - radius)) - radius);
  }
  return max(bounds, max(shoulder - p.x, p.x - size.x + shoulder));
}
float shapeDistance(float2 q, float2 halfSize, float radius, float dpi) {
  [branch] if (optical.x > 0.0) {
    float radial = length(q);
    return max(radial - (min(halfSize.x, halfSize.y) - 8.0 * dpi), optical.x - radial);
  }
  [branch] if (optical.y < -0.5) {
    float2 size = halfSize * 2.0;
    float2 p = float2(q.x + halfSize.x, halfSize.y - q.y);
    float shapeScale = readability.z > 0.0 ? readability.z : dpi;
    float shoulder = min(10.0 * shapeScale, size.y * 0.25);
    float bottomRadius = min(28.0 * shapeScale, size.y * 0.25);
    return lerp(roundedBoxDistance(p - halfSize, halfSize, radius), islandDistance(p, size, shoulder, bottomRadius),
                saturate(-optical.y - 1.0));
  }
  return continuousRoundedRectSDF(q, halfSize, radius);
}
float shadowAt(float2 q, float2 halfSize, float radius, float dpi) {
  [branch] if (optical.x > 0.0 || shadowControl.x <= 0.0) return 0.0;
  float d = shapeDistance(q + shadowControl.zw * dpi, halfSize, radius, dpi) / dpi;
  return 0.6 * shadowControl.x * exp(-abs(d) / shadowControl.y);
}
float3 shadedBackground(float2 q, float2 screenPoint, float2 offsetUp, float blurMix, float2 halfSize, float radius, float dpi, float3 fallback) {
  float2 samplePoint = screenPoint + float2(offsetUp.x, -offsetUp.y);
  float regularRadius = max(blurControl.x, 1.0);
  float3 soft = softBackground(samplePoint, fallback, regularRadius);
  float3 colour;
  [branch] if (blurMix >= 0.999) {
    colour = soft;
  } else if (blurControl.x > 1.5) {
    colour = lerp(tapKnown(samplePoint, fallback, 0.0), soft, blurMix);
  } else {
    float3 sharp = tapKnown(samplePoint, fallback, 0.0);
    colour = lerp(sharp, soft, blurMix);
  }
  colour = gradeBackground(saturate(colour - shadowAt(q + offsetUp, halfSize, radius, dpi)));
  return colour;
}
float4 shadowPixel(float3 background, float known, float shadow) {
  float least = min(background.r, min(background.g, background.b));
  float alpha = saturate(shadow / max(max(least, shadow), 0.00001));
  float4 subtracted = float4(max(background * alpha - shadow, 0.0), alpha);
  return lerp(float4(0.0, 0.0, 0.0, shadow), subtracted, known);
}
float uncompand(float a) { return a > 0.04045 ? pow(max((a + 0.055) / 1.055, 0.0), 2.4) : a / 12.92; }
float compand(float a) { return a <= 0.0031308 ? 12.92 * a : 1.055 * pow(max(a, 0.0), 0.41666666666) - 0.055; }
float labForward(float x) { return x > 0.00885645167 ? pow(max(x, 0.0), 0.333333333) : 7.78703703704 * x + 0.13793103448; }
float labInverse(float x) { return x > 0.206897 ? x * x * x : 0.12841854934 * (x - 0.137931034); }
static const float3 kWhite = float3(0.95045592705, 1.0, 1.08905775076);
float3 srgbToLab(float3 srgb) {
  float3 rgb = float3(uncompand(srgb.r), uncompand(srgb.g), uncompand(srgb.b));
  float3 xyz = float3(
    dot(rgb, float3(0.4124, 0.3576, 0.1805)),
    dot(rgb, float3(0.2126, 0.7152, 0.0722)),
    dot(rgb, float3(0.0193, 0.1192, 0.9505))) / kWhite;
  float3 f = float3(labForward(xyz.x), labForward(xyz.y), labForward(xyz.z));
  return float3(116.0 * f.y - 16.0, 500.0 * (f.x - f.y), 200.0 * (f.y - f.z));
}
float3 labToSrgb(float3 lab) {
  float w = (lab.x + 16.0) / 116.0;
  float3 xyz = kWhite * float3(labInverse(w + lab.y / 500.0), labInverse(w), labInverse(w - lab.z / 200.0));
  float3 rgb = float3(
    dot(xyz, float3(3.2406255, -1.537208, -0.4986286)),
    dot(xyz, float3(-0.9689307, 1.8757561, 0.0415175)),
    dot(xyz, float3(0.0557101, -0.2040211, 1.0569959)));
  return float3(compand(rgb.r), compand(rgb.g), compand(rgb.b));
}
float3 glareTint(float3 srgb, float k) {
  float3 lab = srgbToLab(srgb);
  float chroma = length(lab.yz);
  float2 hue = chroma > 0.000001 ? lab.yz / chroma : float2(1.0, 0.0);
  lab.x = clamp(lab.x + 150.0 * k, 0.0, 120.0);
  lab.yz = hue * (chroma + 30.0 * k);
  return labToSrgb(lab);
}
)" R"(
float2 rectangleContourPhase(float2 cssPoint) {
  int count = min(int(contourInfo.x + 0.5), 128);
  float bestDistance = 1e30;
  float fraction = 0.0;
  [loop] for (int i = 0; i < count; i++) {
    float4 a = contourPoints[i];
    int following = i + 1 < count ? i + 1 : 0;
    float4 b = contourPoints[following];
    float2 edge = b.xy - a.xy;
    float t = saturate(dot(cssPoint - a.xy, edge) / max(dot(edge, edge), 0.000001));
    float2 delta = cssPoint - lerp(a.xy, b.xy, t);
    float squared = dot(delta, delta);
    if (squared < bestDistance) {
      bestDistance = squared;
      fraction = lerp(a.z, b.z + (following == 0 ? 1.0 : 0.0), t);
    }
  }
  float phase = 4.0 * PI * fraction;
  return float2(cos(phase), sin(phase));
}
float2 doublePhase(float2 v, float denominator) {
  return float2(v.x * v.x - v.y * v.y, 2.0 * v.x * v.y) / max(denominator, 1e-12);
}
float4 main(float4 position : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
  float2 screenPoint = surfaceOrigin + uv * surfaceSize;
  float2 halfSize = lensSize * 0.5;
  float dpi = max(effect.w, 0.5);
  float2 q = float2(screenPoint.x - lensOrigin.x - halfSize.x, lensOrigin.y + halfSize.y - screenPoint.y);
  float radius = min(contourInfo.y, min(halfSize.x, halfSize.y));
  float distancePx = shapeDistance(q, halfSize, radius, dpi);
  float distanceCss = distancePx / dpi;

  float2 surfaceMaximum = surfaceOrigin + surfaceSize;
  float surfaceEdge = min(min(screenPoint.x - surfaceOrigin.x, surfaceMaximum.x - screenPoint.x),
                          min(screenPoint.y - surfaceOrigin.y, surfaceMaximum.y - screenPoint.y));
  float shadow = 0.0;
  [branch] if (blurControl.z > 0.0) {
    float shadowFade = (1.0 - smoothstep(blurControl.z - blurControl.w, blurControl.z, distanceCss)) * saturate(surfaceEdge / (8.0 * dpi));
    shadow = shadowAt(q, halfSize, radius, dpi) * shadowFade;
  }
  float coverage = 1.0 - smoothstep(-kSilhouetteBlend, kSilhouetteBlend, distancePx);
  if (coverage <= 0.0 && shadow <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);

  float4 direct = desktopTexture.SampleLevel(linearClamp, sampleUv(screenPoint), 0);
  float3 fallback = direct.rgb / max(direct.a, 0.0001);
  float4 outside = edgeControl2.w > 0.5 ? float4(0.0, 0.0, 0.0, shadow)
                                       : shadowPixel(fallback, saturate(direct.a), shadow);
  if (coverage <= 0.0) return outside;
  if (direct.a < 0.0001) return float4(0.0, 0.0, 0.0, 0.0);

  float inside = -distanceCss;
  float thickness = max(glassControl.x, 0.001);
  float s = saturate(inside / thickness);
  float edgeMask = s < 1.0 ? 1.0 : 0.0;

  // Dark edge band: its width plus its soft edge and a two pixel guard.
  // These are the original studio rim controls; they are kept alongside the
  // v3 height-field refraction so the familiar bright outline / directional
  // shadow on the lip does not disappear.
  float edgeWidth = edgeControl.z;
  float edgeSoftness = max(edgeControl2.y, 0.5 / dpi);
  bool rimBand = edgeControl.y > 0.0 && edgeWidth > 0.0001 && abs(distanceCss) < edgeWidth + edgeSoftness + 2.0 / dpi;

  float2 gradient = float2(0.0, 0.0);
  [branch] if (edgeMask > 0.0 || rimBand) {
    gradient = 0.5 * float2(
      shapeDistance(q + float2(1.0, 0.0), halfSize, radius, dpi) - shapeDistance(q - float2(1.0, 0.0), halfSize, radius, dpi),
      shapeDistance(q + float2(0.0, 1.0), halfSize, radius, dpi) - shapeDistance(q - float2(0.0, 1.0), halfSize, radius, dpi));
  }
  float3 tint = tintControl.rgb;
  float3 colour;
  [branch] if (edgeMask <= 0.0) {
    colour = shadedBackground(q, screenPoint, float2(0.0, 0.0), 1.0, halfSize, radius, dpi, fallback);
    colour = lerp(colour, tint, tintControl.a * 0.8);
  } else {
    // One wide, smooth bevel height field drives refraction. A planar
    // (linear) slope keeps the refraction band broad across the glass
    // thickness; the earlier cubic slope concentrated all displacement in the
    // outer few pixels, which made passing snow detail seem to disappear.
    float slope = 2.0 * (1.0 - s);
    float2 nxy = gradient * (slope * 0.90);
    float3 normal = normalize(float3(nxy, 1.0));
    float refractStrength = thickness * 0.55 * (glassControl.z / 0.05) * saturate(glassControl.y * 0.7);
    float2 offsetCss = -normal.xy * (refractStrength * 0.55 / max(normal.z, 0.35));
    float2 offsetUp = offsetCss * dpi;
    float spread = 0.012 * glassControl.w;
    float blurMix = blurControl.y > 0.5 ? 1.0 : s;
    float3 refracted = float3(
      shadedBackground(q, screenPoint, offsetUp * (1.0 + spread), blurMix, halfSize, radius, dpi, fallback).r,
      shadedBackground(q, screenPoint, offsetUp, blurMix, halfSize, radius, dpi, fallback).g,
      shadedBackground(q, screenPoint, offsetUp * (1.0 - spread), blurMix, halfSize, radius, dpi, fallback).b);
    colour = lerp(refracted, tint, tintControl.a * 0.8);

    // Rim lighting uses the original studio SDF normal so the bright edge
    // returns at the same 1-2 CSS px width as before.
    float2 rimNormal = gradient * (1414.213562 / kReferenceHeight);
    float normalLength = length(rimNormal);
    float2 facing = normalLength > 0.000001 ? rimNormal / normalLength : float2(0.0, 0.0);

    // Pointer point light: a finite source hovering just outside the rim in
    // the cursor's direction.
    float2 restLight = float2(-0.62, -0.85);
    float2 pointerLight = motion.zw;
    float pointerValid = step(0.0001, dot(pointerLight, pointerLight));
    float pointerActivity = saturate(length(pointerLight - restLight) * 1.5) * pointerValid;
    float pointerActive = 0.0;
    float pointerAttenuation = 0.0;
    float2 lightPosition = float2(0.0, 0.0);
    float lightHeight = thickness * 1.35;
    [branch] if (pointerActivity > 0.001 && glareControl.y > 0.0) {
      float2 pointerUp = float2(pointerLight.x, -pointerLight.y);
      float pointerLength = length(pointerUp);
      float centreFade = smoothstep(0.08, 0.22, pointerLength);
      pointerActive = pointerActivity * centreFade;
      float2 pointerCss = pointerUp * (halfSize / dpi);
      float2 halfCss = halfSize / dpi;
      float2 lightDirection2D = pointerLength > 0.0001
          ? pointerCss / max(length(pointerCss), 0.0001)
          : float2(0.0, 1.0);
      float2 absDirection = abs(lightDirection2D);
      float2 boxHit = halfCss / max(absDirection, float2(0.0001, 0.0001));
      float rimDistance = min(boxHit.x, boxHit.y) + thickness * 0.6;
      lightPosition = lightDirection2D * rimDistance;
      float2 qCss = q / dpi;
      float3 toLight = float3(lightPosition - qCss, lightHeight);
      float lightDistance = max(length(toLight), 0.0001);
      pointerAttenuation = (lightHeight * lightHeight) / max(lightDistance * lightDistance, 1.0);
    }

    // Fresnel: (1 + hardness + d * (500 / range)^2 / 1500)^5, d in CSS px.
    float fresnelSlope = 500.0 / max(glareControl2.w, 0.01);
    float fresnelRim = max(1.0 + edgeControl.x + distanceCss * fresnelSlope * fresnelSlope / 1500.0, 0.0);
    float fresnel = saturate(fresnelRim * fresnelRim * fresnelRim * fresnelRim * fresnelRim);
    float3 fresnelColour = float3(1.0, 1.0, 1.0);
    [branch] if (tintControl.a > 0.0) {
      float3 lab = srgbToLab(lerp(float3(1.0, 1.0, 1.0), tint, tintControl.a * 0.5));
      lab.x = clamp(lab.x + 20.0 * fresnel * glareControl2.z, 0.0, 100.0);
      fresnelColour = labToSrgb(lab);
    }
    float2 keyLight = normalize(float2(-0.55, 0.85));
    float keyRim = 0.22 + 0.78 * saturate(0.5 + 0.5 * dot(facing, keyLight));
    colour = lerp(colour, fresnelColour,
        fresnel * glareControl2.z * 0.7 * normalLength * keyRim);

    // Studio glare: the luminous inner band that gives the original material
    // its glass sheen rather than a flat frosted panel.
    float glareSlope = 500.0 / max(glareControl.z, 0.01);
    float glareRim = max(1.0 + glareControl.w + distanceCss * glareSlope * glareSlope / 1500.0, 0.0);
    float geometry = saturate(glareRim * glareRim * glareRim * glareRim * glareRim);

    float angle = 0.0;
    if (dot(facing, facing) >= 0.000000000001) {
      angle = atan2(facing.y, facing.x);
      if (angle < 0.0) angle += 2.0 * PI;
    }
    float glareAngle = (angle - PI / 4.0 + glareControl.x) * 2.0;
    bool farSide = (glareAngle > PI * 1.5 && glareAngle < PI * 3.5) || glareAngle < -PI * 0.5;
    float angular = (0.5 + sin(glareAngle) * 0.5) * (farSide ? 1.2 * glareControl2.y : 1.2) * glareControl.y;
    angular = saturate(pow(max(angular, 0.0), 0.1 + glareControl2.x * 2.0));
    float3 glare = glareTint(lerp(refracted, tint, tintControl.a * 0.5), angular * geometry);
    colour = lerp(colour, glare, angular * geometry * normalLength);

    // Pointer light: a grazing-angle specular strictly on the outer rim.
    [branch] if (pointerActive > 0.001 && glareControl.y > 0.0) {
      float2 qCss = q / dpi;
      float3 toLight = float3(lightPosition - qCss, lightHeight);
      float2 light2D = toLight.xy / max(length(toLight.xy), 0.0001);
      float facingLight = saturate(dot(facing, light2D));
      float rimBandMask = saturate(1.0 - inside / (thickness * 0.35));
      rimBandMask *= rimBandMask;
      float pointerSpec = min(pow(facingLight, 8.0) * pointerAttenuation
          * rimBandMask * pointerActive * glareControl.y, 0.70);
      colour += float3(1.0, 0.99, 0.975) * pointerSpec;
    }
  }

  // Dark edge: darkest where the light leaves the rim, over range (and its
  // fade) of the way round. Restored from the original studio material.
  float rimShade = 0.0;
  [branch] if (rimBand) {
    float2 phase = doublePhase(gradient, dot(gradient, gradient));
    float antialias = 0.002;
    [branch] if (contourInfo.x > 1.5) {
      phase = lerp(rectangleContourPhase(q / dpi), phase, saturate(edgeControl2.z));
      antialias = max(contourPoints[0].w / dpi, 0.00001);
    }
    float signal = dot(phase, float2(cos(2.0 * glareControl.x), -sin(2.0 * glareControl.x)));
    float progress = acos(clamp(signal, -1.0, 1.0)) / PI;
    float range = saturate(edgeControl.w);
    float fade = range * saturate(edgeControl2.x);
    rimShade = (1.0 - smoothstep(max(range - max(fade, antialias), 0.0), max(range, 0.00001), progress)) * step(0.00001, range);
  }
  float darkEdge = edgeControl.y * rimShade *
      (1.0 - smoothstep(max(edgeWidth - edgeSoftness, 0.0), edgeWidth + edgeSoftness, max(inside, 0.0)));
  colour = saturate(colour * (1.0 - saturate(darkEdge)));

  float alpha = coverage * saturate(direct.a);
  float4 result = float4(colour * alpha, alpha) + outside * (1.0 - alpha);
  float2 pixel = floor(screenPoint);
  float pattern = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
  float3 threshold = frac(pattern + float3(0.0, 0.381966, 0.618034));
  float3 dithered = floor(saturate(result.rgb) * 255.0 + threshold) / 255.0;
  float ditheredAlpha = floor(saturate(result.a) * 255.0 + pattern) / 255.0;
  return float4(min(dithered, ditheredAlpha), ditheredAlpha);
}
)";

inline constexpr MaterialDefinition kIceGlassV3Material = {
  "ice-glass-v3",
  kLiquidGlassVertexShader,
  kIceGlassV3PixelShader,
};

}  // namespace lume_materials
