#pragma once
#include "core/application_settings/application_settings.h"
#include <optional>
#include <string>
#include <string_view>

namespace lume::remake {
struct UpgradeStartupTask {
    bool exists = false;
    bool currentUser = false;
    bool interactive = false;
    bool enabled = false;
    std::wstring executable, arguments;
};
class UpgradeStartupPort {
public:
    virtual ~UpgradeStartupPort() = default;
    virtual bool ReadValue(std::wstring_view name, bool approval,
        application_settings::StartupEntry&) = 0;
    virtual bool ReplaceValue(std::wstring_view name, bool approval,
        const application_settings::StartupEntry& expected,
        const application_settings::StartupEntry& replacement) = 0;
    virtual bool ReadTask(std::wstring_view name, UpgradeStartupTask&) = 0;
    virtual bool RemoveTask(std::wstring_view name, const UpgradeStartupTask& expected) = 0;
};
struct UpgradeStartupResult {
    bool ok = false;
    bool changed = false;
    std::string error;
};

// Testable migration from the preview's Lumedesktop key to the original Lume
// startup identity. Registry replacements compare the previously read bytes.
UpgradeStartupResult UpgradeStartup(UpgradeStartupPort&, const std::wstring& executable,
    std::optional<bool> savedAutostart = {}, const std::wstring& previousPreviewExecutable = {}) noexcept;

// Run in the desktop user's process after profile import, before settings
// restore. This never runs in an elevated installer's possibly different HKCU.
UpgradeStartupResult PrepareStartupUpgrade(const std::wstring& executable,
    std::optional<bool> savedAutostart = {}) noexcept;
}
