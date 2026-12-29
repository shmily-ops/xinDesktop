#include "apps/shell/dock_tray_requests.h"
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {
namespace cc = lume::platform::windows::control_center;
using lume::shell::DockTrayRequests;
using Placement = cc::TrayPlacement;

void Require(bool ok, int line) {
    if (!ok) {
        std::cerr << "Dock tray request failure at line " << line << std::endl;
        std::abort();
    }
}
#define Check(condition) Require((condition), __LINE__)

// An isolated backend with real HWNDs but no Explorer, UI Automation or input.
// The worker may still be publishing its state when a fake Shell call returns,
// so wait for the OS thread to exit before testing an idle session.
struct Backend {
    enum class Pause { None, Opening, Publishing, Closing };
    struct Call {
        LONG anchor;
        Placement placement;
        HWND closing;
        HANDLE thread;
    };
    const DWORD ui = GetCurrentThreadId();
    HWND popup = nullptr;
    std::atomic<HWND> visible{nullptr};
    HANDLE resume = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::atomic<Pause> pause{Pause::None};
    std::mutex mutex;
    std::condition_variable entered;
    std::vector<Call> calls;

    Pause Enter(LONG anchor, Placement placement, HWND closing) {
        Check(GetCurrentThreadId() != ui);
        HANDLE thread = nullptr;
        Check(DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                              &thread, SYNCHRONIZE, FALSE, 0) != FALSE);
        const auto mode = pause.exchange(Pause::None);
        {
            std::lock_guard lock(mutex);
            calls.push_back({anchor, placement, closing, thread});
        }
        entered.notify_one();
        if (mode != Pause::None) Check(WaitForSingleObject(resume, 4000) == WAIT_OBJECT_0);
        return mode;
    }
    void Await(std::size_t count) {
        std::unique_lock lock(mutex);
        Check(entered.wait_for(lock, std::chrono::seconds(4), [&] { return calls.size() >= count; }));
    }
    void Finished(std::size_t count) {
        Await(count);
        HANDLE worker;
        {
            std::lock_guard lock(mutex);
            worker = calls.back().thread;
        }
        Check(WaitForSingleObject(worker, 4000) == WAIT_OBJECT_0);
        std::lock_guard lock(mutex);
        Check(calls.size() == count);
    }
    ~Backend() {
        for (const auto& call : calls) CloseHandle(call.thread);
        CloseHandle(resume);
    }
} backend;
}

namespace lume::platform::windows::diag {
void Log(std::string_view, std::string_view) { Check(false); }
}
namespace lume::platform::windows::control_center {
HWND VisibleTrayOverflow() { return backend.visible.load(); }
bool OpenTrayOverflow(POINT anchor, TrayPlacement placement, const std::function<bool()>& cancelled) {
    const auto mode = backend.Enter(anchor.x, placement, nullptr);
    if (mode == Backend::Pause::Opening) {
        Check(cancelled());
        return false;
    }
    // Simulate cancellation after the platform's last check, just before
    // publishing a successfully placed popup to the worker.
    if (mode != Backend::Pause::Publishing) Check(!cancelled());
    backend.visible = backend.popup;
    return true;
}
bool CloseTrayOverflow(HWND expected) {
    backend.Enter(0, TrayPlacement::Below, expected);
    return backend.visible.compare_exchange_strong(expected, nullptr);
}
}

int main() {
    const auto window = [] {
        return CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    };
    const HWND first = window(), second = window();
    backend.popup = window();
    Check(first && second && backend.popup && backend.resume);
    int reveals = 0;
    const auto before = [&] { Check(GetCurrentThreadId() == backend.ui); ++reveals; };
    const auto click = [&](DockTrayRequests& session, HWND owner, LONG x, bool strip = false) {
        session.Toggle(owner, strip, {x - 20, 0, x + 20, 40}, {x, 48},
                       strip ? Placement::Below : Placement::Above, before);
    };
    DockTrayRequests session;
    // A second press cancels the pending open even when magnification has
    // changed its pixel anchor. A cancellation never renews taskbar reveal.
    backend.pause = Backend::Pause::Opening;
    click(session, first, 400);
    backend.Await(1);
    click(session, first, 404);
    SetEvent(backend.resume);
    backend.Finished(1);
    Check(!backend.visible.load() && reveals == 1);

    // Multiple switches while Explorer is busy retain only the final target.
    backend.pause = Backend::Pause::Opening;
    click(session, first, 400);
    backend.Await(2);
    click(session, first, 640, true);
    click(session, second, -800);
    SetEvent(backend.resume);
    backend.Finished(3);
    Check(backend.calls[2].anchor == -800 && backend.calls[2].placement == Placement::Above);
    Check(backend.visible.load() == backend.popup && reveals == 2);
    click(session, first, 480);
    backend.Finished(4);
    click(session, first, 640, true);
    backend.Finished(5);
    Check(backend.calls[3].anchor == 480 && backend.calls[4].placement == Placement::Below && reveals == 2);

    // Reopening from a different screen while closing is serialized.
    backend.pause = Backend::Pause::Closing;
    click(session, first, 640, true);
    backend.Await(6);
    click(session, second, -720);
    SetEvent(backend.resume);
    backend.Finished(7);
    Check(backend.calls[5].closing == backend.popup && backend.calls[6].anchor == -720);
    Check(backend.visible.load() == backend.popup && reveals == 2);
    click(session, second, -720);
    backend.Finished(8);
    Check(!backend.visible.load() && backend.calls[7].closing == backend.popup && reveals == 2);

    // Shutdown must not depend on the lifetime of the session or UI callbacks.
    backend.pause = Backend::Pause::Publishing;
    {
        DockTrayRequests stopping;
        click(stopping, first, 400);
        backend.Await(9);
        stopping.Cancel();
    }
    SetEvent(backend.resume);
    backend.Finished(10);
    Check(!backend.visible.load() && backend.calls[9].closing == backend.popup && reveals == 3);

    // An external replacement must not be dismissed by a stale close request.
    click(session, first, 400);
    backend.Finished(11);
    backend.visible = second;
    session.Cancel();
    backend.Finished(12);
    Check(backend.calls[11].closing == backend.popup && backend.visible.load() == second);
    DestroyWindow(backend.popup);
    DestroyWindow(second);
    DestroyWindow(first);
    std::cout << "PASS Dock tray toggle, coalescing, relocation and shutdown\n";
}
