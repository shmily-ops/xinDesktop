#include "platform/windows/organizer/menu_style_settings.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"
#include <cstdint>
#include <filesystem>
#include <utility>

namespace lume::platform::windows {
namespace {
using Json = nlohmann::json;
constexpr std::size_t FileLimit = 8192;

std::uint32_t Integer(const Json& doc, const char* key, std::uint32_t fallback) {
    const auto found = doc.find(key);
    if (found == doc.end() || (!found->is_number_unsigned() && !found->is_number_integer())) return fallback;
    const auto value = found->get<std::int64_t>();
    if (value < 0 || value > 1000) return fallback;
    return static_cast<std::uint32_t>(value);
}
}

bool ReadMenuStyle(const std::string& absoluteFilePath, MenuStyleOptions& out) {
    if (absoluteFilePath.empty()) return false;
    try {
        if (!std::filesystem::u8path(absoluteFilePath).is_absolute()) return false;
    } catch (...) {
        return false;
    }
    LocalSettingsFileStore files;
    if (!files.Exists(absoluteFilePath)) {
        out = DefaultMenuStyle;
        return true;
    }
    std::string text;
    if (!files.ReadBounded(absoluteFilePath, FileLimit, text)) return false;
    try {
        const auto doc = Json::parse(text, nullptr, false);
        if (!doc.is_object() || Integer(doc, "version", 0) != 1) return false;
        MenuStyleOptions value = DefaultMenuStyle;
        value.theme = Integer(doc, "theme", value.theme);
        value.corner = Integer(doc, "corner", value.corner);
        value.blur = Integer(doc, "blur", value.blur);
        value.opacity = Integer(doc, "opacity", value.opacity);
        value.endTaskAccent = Integer(doc, "endTaskAccent", value.endTaskAccent);
        value.streamline = Integer(doc, "streamline", value.streamline);
        out = SanitizeMenuStyle(value);
        return true;
    } catch (...) {
        return false;
    }
}

bool WriteMenuStyle(const std::string& absoluteFilePath, const MenuStyleOptions& value) {
    if (absoluteFilePath.empty()) return false;
    try {
        if (!std::filesystem::u8path(absoluteFilePath).is_absolute()) return false;
    } catch (...) {
        return false;
    }
    const auto stored = SanitizeMenuStyle(value);
    Json doc{{"version", 1}, {"theme", stored.theme}, {"corner", stored.corner},
             {"blur", stored.blur}, {"opacity", stored.opacity},
             {"endTaskAccent", stored.endTaskAccent}, {"streamline", stored.streamline}};
    LocalSettingsFileStore files;
    const auto temporary = absoluteFilePath + ".tmp";
    try {
        if (!files.Write(temporary, doc.dump(2))) return false;
    } catch (...) {
        return false;
    }
    if (files.Rename(temporary, absoluteFilePath)) return true;
    files.Remove(temporary);
    return false;
}

bool MenuStyleSettings::Initialize(const std::string& absoluteFilePath) {
    path_.clear();
    values_ = DefaultMenuStyle;
    if (!ReadMenuStyle(absoluteFilePath, values_)) return false;
    path_ = absoluteFilePath;
    return true;
}

bool MenuStyleSettings::Save(const MenuStyleOptions& next) {
    if (path_.empty()) return false;
    const auto stored = SanitizeMenuStyle(next);
    if (!WriteMenuStyle(path_, stored)) return false;
    values_ = stored;
    return true;
}

}
