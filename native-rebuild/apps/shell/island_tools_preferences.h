#pragma once
#include "core/dynamic_island/clipboard_policy.h"
#include "core/settings/file_store.h"
#include <string>

namespace lume::shell {
struct IslandToolsSettings {
    bool clipboardEnabled = true;
    bool stashEnabled = true;
    int clipboardLimit = 20;
    dynamic_island::ClipboardPolicy history{};
};

class IslandToolsPreferences final {
public:
    IslandToolsPreferences(settings::IFileStore&, const std::string& islandPreferencesPath,
                           const IslandToolsSettings& defaults = {});
    const IslandToolsSettings& Snapshot() const { return preferences_; }
    const std::string& Error() const { return error_; }
    // Failed writes preserve both the confirmed preferences and source file.
    bool Commit(const IslandToolsSettings&);
private:
    void Load();
    settings::IFileStore& files_;
    std::string path_;
    IslandToolsSettings preferences_;
    std::string error_;
};
}
