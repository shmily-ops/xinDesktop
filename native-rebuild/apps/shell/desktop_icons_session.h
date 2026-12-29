#pragma once
#include "core/desktop_icons/desktop_icons_store.h"
#include "core/ui/page_bridge.h"
#include "platform/windows/desktop_icons/desktop_icons_runtime.h"
#include <functional>
#include <memory>
#include <optional>

namespace lume::shell {
struct DesktopIconsStatus {
    platform::windows::DesktopIconsSnapshot state;
    desktop_icons::LoadState loaded;
};

class DesktopIconsSession final {
public:
    using Notify = std::function<void(const std::wstring&, bool)>;
    DesktopIconsSession(HINSTANCE, std::string path, Notify,
        settings::IFileStore* files = nullptr,
        platform::windows::DesktopIconsRuntime::Discover discover = platform::windows::FindDesktopIconsTargets,
        platform::windows::DesktopIconsRuntime::Observe observe = platform::windows::ObserveDesktopIcons);
    ~DesktopIconsSession();
    // Only a new profile uses the host default. A failed load must stay inactive.
    bool Restore(bool enabledWhenFresh = false);
    DesktopIconsStatus Snapshot() const;
    bool Apply(desktop_icons::Preferences);
    std::optional<std::wstring> HandlePage(ui::PageCommand);
    std::wstring State() const;
    bool Running() const;
    bool HasRecovery() const;
    bool Shutdown();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
