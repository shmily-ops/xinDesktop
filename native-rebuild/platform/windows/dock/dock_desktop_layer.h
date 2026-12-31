#pragma once
#include "platform/windows/widget_ui/foreground_lease.h"
#include <windows.h>
#include <array>
#include <functional>
#include <utility>

namespace lume::platform::windows {
// Dock-only presentation policy. The layer owns the single derived state:
// fullscreen policy, always-on-top and temporary summon are inputs; Place()
// reconciles the pair to exactly one band/visibility presentation.
class DockDesktopLayer final {
public:
    static constexpr UINT Message = WM_APP + 0x7c2;
    static constexpr UINT_PTR FallbackTimer = 0x7c2;

    enum class Presentation {
        Hidden,    // fullscreen protection or shared game-idle suppression
        Resident,  // desktop/icons above, normal applications below
        Topmost,   // always-on-top preference while not summoned
        Summoned,  // temporary fullscreen/user overlay
    };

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
    // The preview popup is a derived child of the Dock presentation: its
    // fullscreen bypass and topmost band follow Summon/EndSummon here instead
    // of being patched separately in DockWindow.
    void PlacePopup(HWND popup);
    void ReleasePopup(HWND popup);
    // Called once when a summon ends without an explicit Restore (for example
    // Win+D exposes the desktop while a fullscreen summon overlay is active).
    void SetSummonEndedCallback(std::function<void()> callback);
    Presentation State() const { return state_; }
    bool Summoned() const { return state_ == Presentation::Summoned; }
    bool FullscreenBypass() const { return summon_.requested && summon_.fullscreen; }
    bool Covered() const { return state_ == Presentation::Hidden; }
private:
    struct SummonState {
        bool requested = false;
        bool fullscreen = false;
        bool startedOnDesktop = false;
        // Foreign foreground temporarily displaced while a fullscreen summon
        // is active. Released only if the Dock still owns the foreground.
        ForegroundLease foreground;
    };
    void Request();
    void EndLowering();
    bool WaitingForGlass(HWND anchor);
    Presentation DesiredPresentation(bool fullscreenBlocking) const;
    bool PlaceSummoned();
    void EndSummon(bool notify);
    void SyncPopup();
    static void CALLBACK Event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    HWND icons_ = nullptr, bar_ = nullptr, popup_ = nullptr;
    ULONGLONG lowerDeadline_ = 0;
    std::array<HWINEVENTHOOK, 4> hooks_{};
    std::function<void()> summonEnded_;
    SummonState summon_;
    Presentation state_ = Presentation::Resident;
    bool pending_ = false, fallback_ = false, alwaysOnTop_ = false;
};
}  // namespace lume::platform::windows
