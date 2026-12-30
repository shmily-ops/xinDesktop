#pragma once

#include <windows.h>

namespace lume::platform::windows {

// Best-effort thread diagnostics and background scheduling hints. Both calls
// resolve their entry points dynamically so older Windows builds simply keep
// their previous behaviour. Never call EnableBackgroundExecution() on a
// thread that drives presentation, input, frame pacing, or media timing.
inline void NameCurrentThread(const wchar_t* name) noexcept {
    using SetThreadDescriptionFn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static const auto setThreadDescription = [] {
        const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        return kernel ? reinterpret_cast<SetThreadDescriptionFn>(
                            reinterpret_cast<void*>(GetProcAddress(kernel, "SetThreadDescription")))
                      : nullptr;
    }();
    if (setThreadDescription && name && *name) setThreadDescription(GetCurrentThread(), name);
}

// Marks the calling thread as an efficiency-class (EcoQoS) background worker.
// Windows may schedule it on low-power cores only while it is eligible; the
// hint is ignored by the scheduler when the thread is on the critical path.
inline bool EnableBackgroundExecution() noexcept {
    using SetThreadInformationFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
    static const auto setThreadInformation = [] {
        const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        return kernel ? reinterpret_cast<SetThreadInformationFn>(
                            reinterpret_cast<void*>(GetProcAddress(kernel, "SetThreadInformation")))
                      : nullptr;
    }();
    struct PowerThrottlingState {
        ULONG Version;
        ULONG ControlMask;
        ULONG StateMask;
    };
    constexpr int ThreadPowerThrottling = 3;
    constexpr ULONG CurrentVersion = 1;
    constexpr ULONG ExecutionSpeed = 1;
    PowerThrottlingState state{CurrentVersion, ExecutionSpeed, ExecutionSpeed};
    return setThreadInformation &&
           setThreadInformation(GetCurrentThread(), ThreadPowerThrottling, &state, sizeof(state)) != FALSE;
}

}  // namespace lume::platform::windows