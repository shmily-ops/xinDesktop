#pragma once
#include <windows.h>
#include <array>

namespace lume::platform::windows {
// Dock-only policy: no application window may be below the Dock. Other desktop
// widgets retain their existing direct-selection behavior.
class DockDesktopLayer final {
public:
    static constexpr UINT Message = WM_APP + 0x7c2;
    static constexpr UINT_PTR FallbackTimer = 0x7c2;
    DockDesktopLayer() = default;
    DockDesktopLayer(const DockDesktopLayer&) = delete;
    DockDesktopLayer& operator=(const DockDesktopLayer&) = delete;
    ~DockDesktopLayer() { Stop(); }
    void Start(HWND icons, HWND bar);
    void SetAlwaysOnTop(bool enabled);
    void Stop();
    void Place();
    bool Summon(bool allowFullscreen = true);
    void Restore(bool place = true);
    void Consumed();
    // True only during shared foreground fullscreen/exclusive protection.
    // Ordinary maximized/background windows just cover the resident Dock.
    bool Summoned() const { return summoned_; }
    bool FullscreenBypass() const { return summoned_ && summonFullscreenBypass_; }
    // A temporary overlay that started over a fullscreen app ends as soon as
    // Win+D (or anything else) exposes the desktop; it must not stay topmost
    // above the restored desktop or fight the resident Dock placement.
    bool DismissForExposedDesktop() const;
    bool Covered() const { return covered_; }
private:
    void Request();
    void EndLowering();
    bool WaitingForGlass(HWND anchor);
    static void CALLBACK Event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    HWND icons_ = nullptr, bar_ = nullptr;
    ULONGLONG lowerDeadline_ = 0;
    std::array<HWINEVENTHOOK, 4> hooks_{};
    bool pending_ = false, covered_ = false, fallback_ = false, summoned_ = false, summonFullscreenBypass_ = false,
         summonStartedOnDesktop_ = false, alwaysOnTop_ = false;
};
}  // namespace lume::platform::windows
