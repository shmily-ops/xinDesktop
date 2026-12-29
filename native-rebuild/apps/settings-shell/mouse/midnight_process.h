#pragma once

#include "apps/settings-shell/mouse/mouse_appearance_controller.h"

#include <windows.h>
#include <future>
#include <utility>

namespace lume::remake::mouse {

// The companion belongs to this shell, not the lifetime of its settings page.
class MidnightProcess final : public MidnightHost {
public:
    explicit MidnightProcess(std::filesystem::path root, Theme theme = Theme::Midnight)
        : root_(std::move(root)), desk_(theme == Theme::DeskPet) {}
    ~MidnightProcess() override;

    std::filesystem::path PreviewPath() const override;
    void RequestPreview(const std::function<void()>& changed) override;
    std::optional<platform::windows::cursor::Pack> DownloadPack() const override;
    bool Available() const override;
    bool Configure(const MidnightOptions& options) override;
    bool ConfigureDesk(const DeskOptions& options, bool resetPosition = false) override;
    bool Start(unsigned size, std::function<void()> exited) override;
    bool Running() const override;
    bool Resize(unsigned size) override;
    void Stop() override;

private:
    HWND FindOverlay() const;
    void Monitor(const std::function<void()>& exited);

    std::filesystem::path root_;
    const bool desk_;
    std::atomic<bool> resetPosition_{false};
    std::atomic<bool> cancelPreview_{false};
    std::future<void> preview_;
    ULONGLONG retryAfter_ = 0;
    std::atomic<WPARAM> options_{0};
    HANDLE process_ = nullptr;
    HANDLE wake_ = nullptr;
    DWORD pid_ = 0;
    std::atomic<unsigned> requested_{0};
    std::thread worker_;
};

} // namespace lume::remake::mouse
