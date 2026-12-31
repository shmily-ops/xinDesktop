#pragma once
#include "platform/windows/material/material_api.h"
#include "platform/windows/material/studio-shape.h"
#include "vendor/nlohmann/json.hpp"
#include <cmath>

// Both hosts store the same shader controls. Widget geometry, acrylic and
// the choice of a global or per-instance profile belong to the caller.
namespace lume::shell::glass_codec {
using Json = nlohmann::json;

struct Field {
    const char* key;
    float IceStudioSettings::*member;
};
// The page and the file use these names; blurEdge, a switch, is handled apart.
inline constexpr Field Fields[]={
    {"refThickness",&IceStudioSettings::refThickness},{"refFactor",&IceStudioSettings::refFactor},
    {"refDistance",&IceStudioSettings::refDistance},{"refDispersion",&IceStudioSettings::refDispersion},
    {"tintRed",&IceStudioSettings::tintRed},{"tintGreen",&IceStudioSettings::tintGreen},
    {"tintBlue",&IceStudioSettings::tintBlue},{"tintAlpha",&IceStudioSettings::tintAlpha},
    {"blurRadius",&IceStudioSettings::blurRadius},
    {"glareAngle",&IceStudioSettings::glareAngle},{"glareFactor",&IceStudioSettings::glareFactor},
    {"glareRange",&IceStudioSettings::glareRange},{"glareHardness",&IceStudioSettings::glareHardness},
    {"glareConvergence",&IceStudioSettings::glareConvergence},
    {"glareOppositeFactor",&IceStudioSettings::glareOppositeFactor},
    {"fresnelFactor",&IceStudioSettings::fresnelFactor},{"fresnelRange",&IceStudioSettings::fresnelRange},
    {"fresnelHardness",&IceStudioSettings::fresnelHardness},
    {"darkEdgeFactor",&IceStudioSettings::darkEdgeFactor},{"darkEdgeWidth",&IceStudioSettings::darkEdgeWidth},
    {"darkEdgeRange",&IceStudioSettings::darkEdgeRange},{"darkEdgeFade",&IceStudioSettings::darkEdgeFade},
    {"darkEdgeSoftness",&IceStudioSettings::darkEdgeSoftness},
    {"darkEdgeLighting",&IceStudioSettings::darkEdgeLighting},
    {"shadowFactor",&IceStudioSettings::shadowFactor},{"shadowExpand",&IceStudioSettings::shadowExpand},
    {"shadowX",&IceStudioSettings::shadowX},{"shadowY",&IceStudioSettings::shadowY},
    {"frostTint",&IceStudioSettings::frostTint},{"frostBlur",&IceStudioSettings::frostBlur},
    {"frostBrightness",&IceStudioSettings::frostBrightness},
};
inline constexpr const char* BlurEdge="blurEdge";

// Three decimals: the finest control step, without float noise in the text.
inline double Rounded(float value) {return std::round(static_cast<double>(value)*1000.0)/1000.0;}

inline Json Encode(const IceStudioSettings& settings) {
    Json result=Json::object();
    for(const auto& field:Fields)result[field.key]=Rounded(settings.*field.member);
    result[BlurEdge]=settings.blurEdge!=0;
    return result;
}
// Unknown or mistyped entries keep the default, so an old or damaged file
// still loads what it can.
inline IceStudioSettings Decode(const Json& value, IceStudioSettings settings=IceStudioSettingsDefaults) {
    if(!value.is_object())return settings;
    for(const auto& field:Fields) {
        const auto found=value.find(field.key);
        if(found!=value.end()&&found->is_number())settings.*field.member=found->get<float>();
    }
    const auto edge=value.find(BlurEdge);
    if(edge!=value.end()&&edge->is_boolean())settings.blurEdge=edge->get<bool>()?1u:0u;
    return lume_studio_shape::Sanitized(settings);
}

}  // namespace lume::shell::glass_codec
