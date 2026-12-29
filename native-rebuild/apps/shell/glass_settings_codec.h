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
    float LumeStudioSettings::*member;
};
// The page and the file use these names; blurEdge, a switch, is handled apart.
inline constexpr Field Fields[]={
    {"refThickness",&LumeStudioSettings::refThickness},{"refFactor",&LumeStudioSettings::refFactor},
    {"refDistance",&LumeStudioSettings::refDistance},{"refDispersion",&LumeStudioSettings::refDispersion},
    {"tintRed",&LumeStudioSettings::tintRed},{"tintGreen",&LumeStudioSettings::tintGreen},
    {"tintBlue",&LumeStudioSettings::tintBlue},{"tintAlpha",&LumeStudioSettings::tintAlpha},
    {"blurRadius",&LumeStudioSettings::blurRadius},
    {"glareAngle",&LumeStudioSettings::glareAngle},{"glareFactor",&LumeStudioSettings::glareFactor},
    {"glareRange",&LumeStudioSettings::glareRange},{"glareHardness",&LumeStudioSettings::glareHardness},
    {"glareConvergence",&LumeStudioSettings::glareConvergence},
    {"glareOppositeFactor",&LumeStudioSettings::glareOppositeFactor},
    {"fresnelFactor",&LumeStudioSettings::fresnelFactor},{"fresnelRange",&LumeStudioSettings::fresnelRange},
    {"fresnelHardness",&LumeStudioSettings::fresnelHardness},
    {"darkEdgeFactor",&LumeStudioSettings::darkEdgeFactor},{"darkEdgeWidth",&LumeStudioSettings::darkEdgeWidth},
    {"darkEdgeRange",&LumeStudioSettings::darkEdgeRange},{"darkEdgeFade",&LumeStudioSettings::darkEdgeFade},
    {"darkEdgeSoftness",&LumeStudioSettings::darkEdgeSoftness},
    {"darkEdgeLighting",&LumeStudioSettings::darkEdgeLighting},
    {"shadowFactor",&LumeStudioSettings::shadowFactor},{"shadowExpand",&LumeStudioSettings::shadowExpand},
    {"shadowX",&LumeStudioSettings::shadowX},{"shadowY",&LumeStudioSettings::shadowY},
    {"frostTint",&LumeStudioSettings::frostTint},{"frostBlur",&LumeStudioSettings::frostBlur},
    {"frostBrightness",&LumeStudioSettings::frostBrightness},
};
inline constexpr const char* BlurEdge="blurEdge";

// Three decimals: the finest control step, without float noise in the text.
inline double Rounded(float value) {return std::round(static_cast<double>(value)*1000.0)/1000.0;}

inline Json Encode(const LumeStudioSettings& settings) {
    Json result=Json::object();
    for(const auto& field:Fields)result[field.key]=Rounded(settings.*field.member);
    result[BlurEdge]=settings.blurEdge!=0;
    return result;
}
// Unknown or mistyped entries keep the default, so an old or damaged file
// still loads what it can.
inline LumeStudioSettings Decode(const Json& value, LumeStudioSettings settings=LumeStudioSettingsDefaults) {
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
