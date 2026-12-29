#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace lume::platform::windows::dock_sources {
// A missing local application can move to a registered location or a newer
// version of the same install. An intact or ambiguous pin is returned verbatim.
// Paths are UTF-8; no launch, preference or shortcut writes.
// A resolved .lnk target may be checked for window matching; launch the link.
std::string RepairDockTarget(const std::string& pinnedPath);

// Per Dock session only. A deleted .lnk without a known identity must not be
// guessed from its filename. Never store user arguments or launch a fallback
// after a dispatch. The caller opens the single returned path, if non-empty.
class DockShortcutCache final {
public:
    struct RegisteredApp { std::wstring appId, executable; };
    using Catalog = std::function<std::vector<RegisteredApp>()>;
    DockShortcutCache();
    explicit DockShortcutCache(Catalog catalog);
    void Refresh(const std::vector<std::string>& pins);
    std::string LaunchPath(const std::string& pin) const;
private:
    Catalog catalog_;
    std::map<std::string, RegisteredApp> links_;
};
}
