#pragma once
#include "platform/windows/material/material_api.h"
#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace lume::remake {

enum class MaterialKind { Liquid, Frosted };
enum class MaterialGroup { Glass, Lighting, Reflection, DarkEdge, Shadow, Frosted };

// The remake has its own profile; the original shell shares the renderer.
inline constexpr auto MaterialDefaults = [] {
    auto profile = LumeStudioSettingsDefaults;
    profile.blurRadius = 1.f;
    profile.blurEdge = 1u;
    return profile;
}();

// The host owns one profile. Components still choose their own material.
class MaterialSettings final {
public:
    bool Initialize(const std::string& absoluteFilePath);
    bool Available() const { return !path_.empty(); }
    // While a slider is moving this remains the last committed snapshot.
    const LumeStudioSettings& Values() const { return values_; }
    bool Save(const LumeStudioSettings& next);
    bool Reset(MaterialKind kind);
    bool ResetGroup(MaterialGroup group);
    void Preview(const LumeStudioSettings& next);
    void CancelPreview();
    float CornerRadius(uint32_t scope, float natural) const;
    bool SaveCornerRadius(uint32_t scope, std::optional<float> radius);

private:
    LumeStudioSettings values_ = MaterialDefaults;
    std::map<uint32_t, float> corners_;
    std::string path_;
    bool previewing_ = false;
};

}  // namespace lume::remake
