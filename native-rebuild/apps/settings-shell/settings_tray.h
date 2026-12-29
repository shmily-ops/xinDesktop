#pragma once
#include <windows.h>

namespace lume::remake {
class SettingsTray final {
public:
    static constexpr UINT Notify = WM_APP + 0x344;
    static constexpr UINT Open = WM_APP + 0x345;
    static constexpr UINT_PTR Retry = 0x7461;
    static constexpr UINT OpenCommand = 0x7401;
    static constexpr UINT ExitCommand = 0x7402;

    const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    void Attach(HWND owner);
    void Remove(HWND owner);
    bool Available() const { return available_; }
    void HandleEvent(HWND owner, LPARAM event, const wchar_t* open, const wchar_t* exit) const;
private:
    bool available_ = false;
};
}
