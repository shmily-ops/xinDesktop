#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
#include "platform/windows/thread_util.h"

namespace lume::platform::windows {
// Shared vblank source for every frame-synced animation in the process.
//
// Each display (HMONITOR) that has at least one active FrameClock gets one
// worker thread that waits on that output's vblank and fans the tick out to
// all subscribed clocks. With seven FrameClocks on the primary display this
// runs one vblank waiter instead of seven, and every animation on the same
// screen ticks on the same refresh edge. Workers exit when their subscriber
// list drains; the hub keeps no thread per window and never joins on a UI
// thread (a stalled adapter can only leave a dormant worker behind).
//
// Subscribers are checked against their state's generation and active flag
// right before posting, so a clock that retargeted or paused can never receive
// a stale frame message from the worker's in-flight snapshot.
struct VBlankClockState {
    std::mutex mutex;
    HWND window = nullptr;
    UINT message = 0;
    std::atomic<bool> active{false}, pending{false};
    std::atomic<std::uint64_t> generation{0};
    std::atomic<std::int64_t> lastVBlank{0};
};

class VBlankClock final {
public:
    struct Subscription {
        HMONITOR monitor = nullptr;
        std::uint64_t id = 0;
    };
    static VBlankClock& Instance() {
        // Intentionally immortal: worker threads outlive static destruction.
        static VBlankClock* instance = new VBlankClock();
        return *instance;
    }
    Subscription Subscribe(HMONITOR monitor, HWND window, UINT message, std::uint64_t generation,
                           const std::shared_ptr<VBlankClockState>& state) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = workers_.find(monitor);
        if (it == workers_.end()) it = workers_.emplace(monitor, std::make_unique<Worker>(monitor)).first;
        Worker& worker = *it->second;
        std::lock_guard<std::mutex> workerLock(worker.mutex);
        const std::uint64_t id = nextId_++;
        worker.subscribers.push_back({id, window, message, generation, state});
        worker.EnsureRunningLocked();
        return {monitor, id};
    }
    void Unsubscribe(const Subscription& subscription) {
        if (!subscription.monitor || !subscription.id) return;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = workers_.find(subscription.monitor);
        if (it == workers_.end()) return;
        Worker& worker = *it->second;
        std::lock_guard<std::mutex> workerLock(worker.mutex);
        auto& list = worker.subscribers;
        list.erase(std::remove_if(list.begin(), list.end(),
            [&](const Subscriber& item) { return item.id == subscription.id; }), list.end());
    }
private:
    struct Subscriber {
        std::uint64_t id = 0;
        HWND window = nullptr;
        UINT message = 0;
        std::uint64_t generation = 0;
        std::shared_ptr<VBlankClockState> state;
    };
    // The vblank of one output. Used only on that output's worker thread;
    // DXGI is loaded on demand so users need no extra link library.
    class VBlankOutput final {
    public:
        VBlankOutput() = default;
        VBlankOutput(const VBlankOutput&) = delete;
        VBlankOutput& operator=(const VBlankOutput&) = delete;
        ~VBlankOutput() { Reset(); if (factory_) factory_->Release(); if (dxgi_) FreeLibrary(dxgi_); }
        bool Wait(HMONITOR monitor) {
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
    struct Worker {
        static constexpr DWORD kMinFallbackDelayMs = 8;
        static constexpr DWORD kMaxFallbackDelayMs = 125;
        explicit Worker(HMONITOR output) : monitor(output) {}
        void EnsureRunningLocked() {
            if (running) return;
            if (thread.joinable()) thread.join();  // a previous worker already exited
            running = true;
            thread = std::thread([this] { Run(); });
        }
        void Run() {
            NameCurrentThread(L"Lume.VBlankClock");
            VBlankOutput output;
            DWORD fallbackDelayMs = kMinFallbackDelayMs;
            for (;;) {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (subscribers.empty()) { running = false; return; }
                }
                // Blocks until this display refreshes; falls back to the next
                // composition, then to an exponential 8..125 ms backoff when
                // neither vblank source is available (remote/headless sessions).
                const bool synced = output.Wait(monitor);
                std::int64_t vblank = 0;
                if (synced) {
                    LARGE_INTEGER at{};
                    QueryPerformanceCounter(&at);
                    vblank = at.QuadPart;
                    fallbackDelayMs = kMinFallbackDelayMs;
                } else if (FAILED(DwmFlush())) {
                    Sleep(fallbackDelayMs);
                    fallbackDelayMs = std::min(fallbackDelayMs * 2, kMaxFallbackDelayMs);
                } else {
                    fallbackDelayMs = kMinFallbackDelayMs;
                }
                std::vector<Subscriber> snapshot;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (subscribers.empty()) { running = false; return; }
                    snapshot = subscribers;
                }
                for (const auto& subscriber : snapshot) {
                    VBlankClockState& state = *subscriber.state;
                    if (!state.active.load(std::memory_order_acquire) ||
                        state.generation.load(std::memory_order_acquire) != subscriber.generation) continue;
                    if (synced) state.lastVBlank.store(vblank, std::memory_order_release);
                    // At most one frame message outstanding per clock.
                    if (!state.pending.exchange(true, std::memory_order_acq_rel) &&
                        !PostMessageW(subscriber.window, subscriber.message,
                                      static_cast<WPARAM>(subscriber.generation), 0))
                        state.pending.store(false, std::memory_order_release);
                }
            }
        }
        HMONITOR monitor = nullptr;
        std::mutex mutex;
        std::vector<Subscriber> subscribers;
        std::thread thread;
        bool running = false;
    };
    std::mutex mutex_;
    std::unordered_map<HMONITOR, std::unique_ptr<Worker>> workers_;
    std::uint64_t nextId_ = 1;
};
}  // namespace lume::platform::windows
