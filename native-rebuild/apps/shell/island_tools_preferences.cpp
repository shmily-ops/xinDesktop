#include "apps/shell/island_tools_preferences.h"
#include "vendor/nlohmann/json.hpp"

namespace lume::shell {
namespace {
using Json = nlohmann::json;
constexpr std::size_t MaxFileBytes = 1024;
Json Encode(const IslandToolsSettings& value) {
    const auto& p = value.history;
    return {{"history", {{"days",p.days},{"order",static_cast<int>(p.order)},{"clearOnExit",p.clearOnExit},
                         {"text",p.text},{"links",p.links},
                         {"images",p.images},{"files",p.files}}},
        {"clipboardEnabled", value.clipboardEnabled}, {"stashEnabled", value.stashEnabled},
        {"clipboardLimit", value.clipboardLimit}};
}
bool Decode(const Json& value, IslandToolsSettings& out) {
    if (!value.is_object() || value.size() != (value.contains("history") ? 4u : 3u) || !value.contains("clipboardEnabled") ||
        !value["clipboardEnabled"].is_boolean() || !value.contains("stashEnabled") ||
        !value["stashEnabled"].is_boolean() || !value.contains("clipboardLimit") ||
        !value["clipboardLimit"].is_number_integer() || value["clipboardLimit"] < 1 ||
        value["clipboardLimit"] > 1000) return false;
    dynamic_island::ClipboardPolicy policy;
    bool wasPaused = false;
    if (value.contains("history")) {
        const auto& h = value["history"];
        // Accept the previous two extra switches. A paused user must be able
        // to see and re-enable recording through the remaining master switch.
        if (h.is_object() && h.size()==9 && h.contains("paused") && h["paused"].is_boolean() &&
            h.contains("flash") && h["flash"].is_boolean()) wasPaused=h["paused"].get<bool>();
        else if (!h.is_object() || h.size()!=7) return false;
        if (!h.contains("days") || !h["days"].is_number_integer() ||
            h["days"]<0 || h["days"]>30 || !h.contains("order") || !h["order"].is_number_integer() ||
            h["order"]<0 || h["order"]>2) return false;
        for (const auto key : {"clearOnExit","text","links","images","files"})
            if (!h.contains(key) || !h[key].is_boolean()) return false;
        policy.order = static_cast<dynamic_island::ClipboardPolicy::Order>(h["order"].get<int>());
        policy.days = h["days"].get<int>();
        policy.clearOnExit = h["clearOnExit"];
        policy.text = h["text"]; policy.links = h["links"]; policy.images = h["images"]; policy.files = h["files"];
        if (!policy.Valid()) return false;
    }
    out = {value["clipboardEnabled"].get<bool>() && !wasPaused, value["stashEnabled"].get<bool>(),
        value["clipboardLimit"].get<int>(), policy};
    return true;
}
}
IslandToolsPreferences::IslandToolsPreferences(settings::IFileStore& files, const std::string& islandPath,
        const IslandToolsSettings& defaults)
    : files_(files), path_(islandPath.empty() ? std::string{} : islandPath + ".tools-settings"),
      preferences_(defaults) { Load(); }
void IslandToolsPreferences::Load() {
    if (path_.empty() || !files_.Exists(path_)) return;
    std::string data;
    if (files_.ReadBounded(path_, MaxFileBytes, data)) {
        const auto value = Json::parse(data, nullptr, false);
        if (value.is_object() && value.size() == 2 && value.contains("version") &&
            value["version"].is_number_integer() && value["version"] == 1 && value.contains("preferences") &&
            Decode(value["preferences"], preferences_)) return;
    }
    error_ = "load";
}
bool IslandToolsPreferences::Commit(const IslandToolsSettings& next) {
    if (!next.history.Valid() || next.clipboardLimit < 1 || next.clipboardLimit > 1000) { error_ = "invalid"; return false; }
    if (path_.empty()) { error_ = "save"; return false; }
    const auto temporary = path_ + ".tmp";
    const auto data = Json{{"version", 1}, {"preferences", Encode(next)}}.dump();
    if (files_.Write(temporary, data) && files_.Rename(temporary, path_)) {
        preferences_ = next; error_.clear(); return true;
    }
    files_.Remove(temporary); error_ = "save"; return false;
}
}
