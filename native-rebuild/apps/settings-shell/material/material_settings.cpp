#include "apps/settings-shell/material/material_settings.h"
#include "apps/shell/glass_settings_codec.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include <filesystem>
#include <initializer_list>

namespace lume::remake {
namespace {
namespace codec = shell::glass_codec;
using platform::windows::LocalSettingsFileStore;
namespace glass_scope = platform::windows::glass_scope;
namespace widget_corner = platform::windows::widget_corner;
using Corners = std::map<uint32_t, float>;
constexpr std::size_t FileLimit = 16 * 1024;

LumeStudioSettings EffectiveProfile(const LumeStudioSettings& requested) {
    auto profile = lume_studio_shape::Sanitized(requested);
    // Edge blur is always enabled in the settings shell.
    profile.blurEdge = 1u;
    return profile;
}

void Publish(const LumeStudioSettings& profile) {
    platform::windows::WidgetMaterialRuntime::SetStudioSettings(
        platform::windows::glass_scope::Global, &profile);
}

bool ReadProfile(const std::string& path, LumeStudioSettings& profile, Corners& corners) {
    LocalSettingsFileStore files;
    if (!files.Exists(path)) return true;
    std::string text;
    if (!files.ReadBounded(path, FileLimit, text)) return false;
    const auto doc = codec::Json::parse(text, nullptr, false);
    if (!doc.is_object() || !doc.contains("version") || !doc["version"].is_number_integer() ||
        doc["version"] != 1 || !doc.contains("profile") || !doc["profile"].is_object()) return false;
    Corners loaded;
    if (doc.contains("corners")) {
        if (!doc["corners"].is_object()) return false;
        for (const auto& entry : doc["corners"].items()) {
            const auto scope = glass_scope::ScopeOfKey(entry.key());
            if (scope == glass_scope::None || !entry.value().is_number()) return false;
            const float radius = entry.value().get<float>();
            if (!(radius >= widget_corner::Minimum && radius <= widget_corner::Maximum)) return false;
            loaded[scope] = radius;
        }
    }
    profile = EffectiveProfile(codec::Decode(doc["profile"], MaterialDefaults));
    corners = std::move(loaded);
    return true;
}

bool StoreProfile(const std::string& path, const LumeStudioSettings& profile, const Corners& corners) {
    LocalSettingsFileStore files;
    const auto tmp = path + ".tmp";
    codec::Json doc{{"version", 1}, {"profile", codec::Encode(profile)}};
    if (!corners.empty()) {
        auto& stored = doc["corners"] = codec::Json::object();
        for (const auto& entry : corners) stored[glass_scope::KeyOf(entry.first)] = entry.second;
    }
    if (!files.Write(tmp, doc.dump(2))) return false;
    if (files.Rename(tmp, path)) return true;
    files.Remove(tmp);
    return false;
}
}  // namespace

bool MaterialSettings::Initialize(const std::string& absoluteFilePath) {
    const auto previous = std::move(corners_);
    corners_.clear();
    path_.clear();
    values_ = MaterialDefaults;
    previewing_ = false;
    bool loaded = false;
    try {
        if (std::filesystem::u8path(absoluteFilePath).is_absolute()) {
            loaded = ReadProfile(absoluteFilePath, values_, corners_);
            // Never replace an unreadable or newer profile with defaults.
            if (loaded) path_ = absoluteFilePath;
        }
    } catch (const std::exception&) {
        loaded = false;
    }
    Publish(values_);
    for (const auto& entry : previous)
        if (!corners_.count(entry.first)) widget_corner::Set(entry.first, nullptr);
    for (const auto& entry : corners_) widget_corner::Set(entry.first, &entry.second);
    return loaded;
}

void MaterialSettings::Preview(const LumeStudioSettings& next) {
    Publish(EffectiveProfile(next));
    previewing_ = true;
}

void MaterialSettings::CancelPreview() {
    if (!previewing_) return;
    Publish(values_);
    previewing_ = false;
}

bool MaterialSettings::Save(const LumeStudioSettings& next) {
    const auto profile = EffectiveProfile(next);
    bool saved = false;
    try {
        saved = !path_.empty() && StoreProfile(path_, profile, corners_);
    } catch (const std::exception&) {
        saved = false;
    }
    if (!saved) {
        CancelPreview();
        return false;
    }
    values_ = profile;
    previewing_ = false;
    Publish(values_);
    return true;
}

float MaterialSettings::CornerRadius(uint32_t scope, float natural) const {
    const auto found = corners_.find(scope);
    return found == corners_.end() ? natural : found->second;
}

bool MaterialSettings::SaveCornerRadius(uint32_t scope, std::optional<float> radius) {
    if (glass_scope::KeyOf(scope).empty() || (radius &&
        !(*radius >= widget_corner::Minimum && *radius <= widget_corner::Maximum))) return false;
    auto next = corners_;
    if (radius) next[scope] = *radius;
    else next.erase(scope);
    try {
        if (path_.empty() || !StoreProfile(path_, values_, next)) return false;
    } catch (const std::exception&) {
        return false;
    }
    corners_ = std::move(next);
    widget_corner::Set(scope, radius ? &*radius : nullptr);
    return true;
}

bool MaterialSettings::Reset(MaterialKind kind) {
    const bool frost = kind == MaterialKind::Frosted;
    auto next = frost ? values_ : MaterialDefaults;
    const auto& source = frost ? MaterialDefaults : values_;
    next.frostTint = source.frostTint;
    next.frostBlur = source.frostBlur;
    next.frostBrightness = source.frostBrightness;
    return Save(next);
}

bool MaterialSettings::ResetGroup(MaterialGroup group) {
    using S = LumeStudioSettings;
    // Start with the last committed profile, never the in-flight slider preview.
    auto next = values_;
    const auto restore = [&](std::initializer_list<float S::*> fields) {
        for (auto field : fields) next.*field = MaterialDefaults.*field;
    };
    switch (group) {
    case MaterialGroup::Glass:
        restore({&S::refThickness, &S::refDistance, &S::refFactor, &S::refDispersion,
                 &S::tintRed, &S::tintGreen, &S::tintBlue, &S::tintAlpha, &S::blurRadius});
        next.blurEdge = MaterialDefaults.blurEdge;
        break;
    case MaterialGroup::Lighting:
        restore({&S::glareAngle, &S::glareFactor, &S::glareRange, &S::glareHardness,
                 &S::glareConvergence, &S::glareOppositeFactor});
        break;
    case MaterialGroup::Reflection:
        restore({&S::fresnelFactor, &S::fresnelRange, &S::fresnelHardness});
        break;
    case MaterialGroup::DarkEdge:
        restore({&S::darkEdgeFactor, &S::darkEdgeWidth, &S::darkEdgeRange, &S::darkEdgeFade,
                 &S::darkEdgeSoftness, &S::darkEdgeLighting});
        break;
    case MaterialGroup::Shadow:
        restore({&S::shadowFactor, &S::shadowExpand, &S::shadowX, &S::shadowY});
        break;
    case MaterialGroup::Frosted:
        return Reset(MaterialKind::Frosted);
    default:
        return false;
    }
    return Save(next);
}
}  // namespace lume::remake
