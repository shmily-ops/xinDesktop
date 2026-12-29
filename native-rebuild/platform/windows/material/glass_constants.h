#pragma once
#include "studio-shape.h"

namespace lume::platform::windows::material {
// Same field order as the production material shaders' b0 cbuffer.
struct GlassConstants {
    float surfaceOrigin[2]{}, surfaceSize[2]{}, outputOrigin[2]{}, outputSize[2]{};
    float lensOrigin[2]{}, lensSize[2]{}, effect[4]{};
    float sampleBoundsMin[2]{}, sampleBoundsMax[2]{};
    float interaction[4]{}, motion[4]{}, readability[4]{}, optical[4]{};
    lume_studio_shape::ShaderConstants studio;
    lume_studio_shape::ControlConstants controls;
};
static_assert(sizeof(GlassConstants) == 2368, "HLSL cbuffer packing");
}  // namespace lume::platform::windows::material
