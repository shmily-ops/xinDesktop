#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include "platform/windows/thread_util.h"

namespace lume::platform::windows {
// Posts `message` to `window` once per refresh of the display the window is on
// (that output's vblank) while running, so animations step in time with the
// screen instead of a 15.6 ms timer. DwmFlush is only the fallback: with mixed
// refresh rates it follows the fastest monitor, so a window on a 60 Hz screen
// next to a 180 Hz one stepped about three times per shown frame, unevenly. At most one frame message is outstanding; the window calls
// Consumed() when it handles it. Pause() is cheap; the thread idles on a
// condition variable until the next Start().
//
// Each Start() for a new target (or after Pause()) bumps the generation and
// delivers it in the message's wParam, so a frame still queued for a previous
// run can be recognised with Matches() and dropped. The worker owns its own
// state: if the destructor cannot join it within a bounded wait (a stalled
// adapter inside WaitForVBlank/DwmFlush), the thread is detached and finishes
// on the shared state alone, so destruction never blocks the UI thread.
class FrameClock final {
public:
    FrameClock() = default;
    FrameClock(const FrameClock&) = delete;
    FrameClock& operator=(const FrameClock&) = delete;
    ~FrameClock() { Shutdown(); }
    void Start(HWND window, UINT message) {
        bool spawn = false;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (!(state_->active.load(std::memory_order_acquire) &&
                    state_->window == window && state_->message == message)) {
                state_->window = window;
                state_->message = message;
                state_->active.store(true, std::memory_order_release);
                // A queued frame may belong to the previous target window. Start a
                // new generation and clear the latch so a destroyed target can
                // never leave the next target waiting forever. Clear the previous
                // vblank too: the first frame must be anchored to this run's
                // refresh, not to a timestamp from an earlier animation.
                state_->pending.store(false, std::memory_order_release);
                state_->lastVBlank.store(0, std::memory_order_release);
                state_->generation.fetch_add(1, std::memory_order_acq_rel);
            }
            spawn = !thread_.joinable();
        }
        if (spawn) {
            std::shared_ptr<State> state = state_;
            thread_ = std::thread([state] { Run(std::move(state)); });
        }
        state_->wake.notify_all();
    }
    void Pause() {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->active.store(false, std::memory_order_release);
        state_->pending.store(false, std::memory_order_release);
    }
    void Consumed() { state_->pending.store(false, std::memory_order_release); }
    // True when `generation` (the message's wParam) belongs to the current run.
    bool Matches(std::uint64_t generation) const {
        return generation == state_->generation.load(std::memory_order_acquire);
    }
    bool Running() const { return state_->active.load(std::memory_order_acquire); }
    // QueryPerformanceCounter value of the last vblank of the window's display
    // the clock waited for; 0 before the first one, or while only DwmFlush works.
    std::int64_t LastVBlank() const { return state_->lastVBlank.load(std::memory_order_acquire); }
private:
    static constexpr DWORD kMinFallbackDelayMs = 8;
    static constexpr DWORD kMaxFallbackDelayMs = 125;
    static constexpr int kShutdownWaitMs = 500;
    struct State {
        std::mutex mutex;
        std::condition_variable wake;
        HWND window = nullptr;
        UINT message = 0;
        std::atomic<bool> active{false}, pending{false}, quit{false}, exited{false};
        std::atomic<std::uint64_t> generation{0};
        std::atomic<std::int64_t> lastVBlank{0};
    };
    void Shutdown() {
        if (!state_) return;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->quit.store(true, std::memory_order_release);
            state_->active.store(false, std::memory_order_release);
        }
        state_->wake.notify_all();
        if (!thread_.joinable()) return;
        bool exited = false;
        {
            std::unique_lock<std::mutex> lock(state_->mutex);
            exited = state_->wake.wait_for(lock, std::chrono::milliseconds(kShutdownWaitMs),
                [this] { return state_->exited.load(std::memory_order_acquire); });
        }
        if (exited) {
            thread_.join();
        } else {
            // Still blocked inside WaitForVBlank/DwmFlush on a stalled display.
            // The worker only touches `state`, sees quit on its next check and
            // exits without ever referring to this object again.
            thread_.detach();
        }
    }
    static void Run(std::shared_ptr<State> state) {
        NameCurrentThread(L"Lume.FrameClock");
        // Owned by the worker thread: DXGI objects are released on the thread
        // that created them even if the thread was detached by Shutdown().
        VBlank vblank;
        DWORD fallbackDelayMs = kMinFallbackDelayMs;
        for (;;) {
            HWND window = nullptr;
            UINT message = 0;
            std::uint64_t generation = 0;
            {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->wake.wait(lock, [&state] { return state->quit.load() || state->active.load(); });
                if (state->quit.load()) break;
                window = state->window;
                message = state->message;
                generation = state->generation.load();
            }
            // Blocks until the window's display refreshes; falls back to the
            // next composition, then to an exponential 8..125 ms backoff when
            // neither vblank source is available (remote/headless sessions).
            const bool synced = vblank.Wait(window);
            if (state->quit.load(std::memory_order_acquire)) break;
            if (synced) {
                LARGE_INTEGER at{};
                QueryPerformanceCounter(&at);
                state->lastVBlank.store(at.QuadPart, std::memory_order_release);
                fallbackDelayMs = kMinFallbackDelayMs;
            } else if (FAILED(DwmFlush())) {
                Sleep(fallbackDelayMs);
                fallbackDelayMs = std::min(fallbackDelayMs * 2, kMaxFallbackDelayMs);
            } else {
                fallbackDelayMs = kMinFallbackDelayMs;
            }
            // Retargeting while DwmFlush blocks must not post to the old
            // (possibly destroyed) window. The next loop will read the new
            // target and generation.
            if (!state->active.load(std::memory_order_acquire) ||
                state->generation.load(std::memory_order_acquire) != generation) continue;
            if (!state->pending.exchange(true, std::memory_order_acq_rel) &&
                !PostMessageW(window, message, static_cast<WPARAM>(generation), 0))
                state->pending.store(false, std::memory_order_release);
        }
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->exited.store(true, std::memory_order_release);
        }
        state->wake.notify_all();
    }
    // The vblank of the output showing a window. Used only on the clock
    // thread; DXGI is loaded on demand so users need no extra link library.
    class VBlank final {
    public:
        VBlank() = default;
        VBlank(const VBlank&) = delete;
        VBlank& operator=(const VBlank&) = delete;
        ~VBlank() { Reset(); if (factory_) factory_->Release(); if (dxgi_) FreeLibrary(dxgi_); }
        bool Wait(HWND window) {
            const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
            if (!output_ || monitor != monitor_ || (factory_ && !factory_->IsCurrent())) Resolve(monitor);
            if (output_ && SUCCEEDED(output_->WaitForVBlank())) return true;
            Reset();  // a removed or changed display: resolve again next frame
            return false;
        }
    private:
        void Reset() { if (output_) { output_->Release(); output_ = nullptr; } monitor_ = nullptr; }
        void Resolve(HMONITOR monitor) {
            Reset();
            if (factory_ && !factory_->IsCurrent()) { factory_->Release(); factory_ = nullptr; }
            if (!factory_) {
                if (!dxgi_) dxgi_ = LoadLibraryW(L"dxgi.dll");
                using Create = HRESULT(WINAPI*)(REFIID, void**);
                const auto create = dxgi_ ? reinterpret_cast<Create>(
                    reinterpret_cast<void*>(GetProcAddress(dxgi_, "CreateDXGIFactory1"))) : nullptr;
                if (!create || FAILED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory_)))) {
                    factory_ = nullptr;
                    return;
                }
            }
            IDXGIAdapter1* adapter = nullptr;
            for (UINT a = 0; !output_ && SUCCEEDED(factory_->EnumAdapters1(a, &adapter)); ++a) {
                IDXGIOutput* candidate = nullptr;
                for (UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, &candidate)); ++o) {
                    DXGI_OUTPUT_DESC description{};
                    if (SUCCEEDED(candidate->GetDesc(&description)) && description.Monitor == monitor) {
                        output_ = candidate;
                        break;
                    }
                    candidate->Release();
                }
                adapter->Release();
            }
            if (output_) monitor_ = monitor;
        }
        HMODULE dxgi_ = nullptr;
        IDXGIFactory1* factory_ = nullptr;
        IDXGIOutput* output_ = nullptr;
        HMONITOR monitor_ = nullptr;
    };
    std::shared_ptr<State> state_ = std::make_shared<State>();
    std::thread thread_;
};
}  // namespace lume::platform::windows
