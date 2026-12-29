#include "platform/windows/performance/performance_monitor.h"
#include "platform/windows/performance/performance_sampler.h"
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

namespace lume::platform::windows {
namespace {
// Only worker threads enter this lock. Mirrored widgets share one query and
// one deadline; changes to a window's demand never wait on PDH on the UI thread.
struct SharedSampler {
    std::mutex mutex;
    std::map<const void*, PerformanceDemand> consumers;
    PerformanceDemand demand;
    PerformanceSampler sampler;
    std::optional<performance::RawSample> previous;
    performance::Snapshot latest;
    std::chrono::steady_clock::time_point next{};

    void UpdateDemand() {
        PerformanceDemand combined;
        for (const auto& entry : consumers) {
            const auto& use = entry.second;
            combined.cpu |= use.cpu;
            combined.memory |= use.memory;
            combined.network |= use.network;
            combined.gpu |= use.gpu;
        }
        if (combined == demand) return;
        if (!combined.gpu && demand.gpu) sampler.ReleaseGpu();
        if (previous) {
            if (!combined.cpu) previous->cpu.reset();
            if (!combined.network) previous->interfaces.reset();
        }
        // A newly requested counter needs a first reading or a fresh baseline.
        if ((combined.cpu && !demand.cpu) || (combined.memory && !demand.memory) ||
            (combined.network && !demand.network) || (combined.gpu && !demand.gpu)) next = {};
        demand = combined;
    }
    void Remove(const void* consumer) {
        std::lock_guard lock(mutex);
        consumers.erase(consumer);
        UpdateDemand();
    }
    performance::Snapshot Read(const void* consumer, PerformanceDemand requested,
                               std::chrono::steady_clock::time_point& deadline) {
        std::lock_guard lock(mutex);
        auto& use = consumers[consumer];
        if (use != requested) {
            use = requested;
            UpdateDemand();
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= next) {
            auto raw = sampler.Read(demand);
            latest = performance::CreateSnapshot(raw, previous ? &*previous : nullptr);
            // GPU percentages are instantaneous. Only CPU and NIC counters
            // need the previous sample; don't retain thousands of engine names.
            raw.engines.reset();
            previous = std::move(raw);
            next = now + std::chrono::seconds(1);
        }
        deadline = next;
        auto result = latest;
        if (!requested.cpu) result.cpu.reset();
        if (!requested.memory) {
            result.memory.reset();
            result.totalMemory = result.usedMemory = 0;
        }
        if (!requested.network) {
            result.upload.reset();
            result.download.reset();
        }
        if (!requested.gpu) result.gpu.reset();
        return result;
    }
};
std::shared_ptr<SharedSampler> AcquireSampler() {
    static std::mutex mutex;
    static std::weak_ptr<SharedSampler> shared;
    std::lock_guard lock(mutex);
    auto source=shared.lock();
    if(!source){source=std::make_shared<SharedSampler>();shared=source;}
    return source;
}
}
struct PerformanceMonitor::State {
    explicit State(std::function<void()> notify) : notify(std::move(notify)) {}
    void Run() {
        std::shared_ptr<SharedSampler> sampler;
        const auto release = [&] {
            if (sampler) sampler->Remove(this);
            sampler.reset();
        };
        try {
            for (;;) {
                std::unique_lock lock(mutex);
                if (!demand.Any()) {
                    lock.unlock();
                    release();
                    lock.lock();
                    wake.wait(lock, [this] { return stop || demand.Any(); });
                }
                if (stop) break;
                const auto requested = demand;
                lock.unlock();
                std::chrono::steady_clock::time_point deadline;
                const bool resumed = !sampler;
                if (resumed) sampler = AcquireSampler();
                const auto next = sampler->Read(this, requested, deadline);
                lock.lock();
                if (stop) break;
                if (requested != demand) continue;
                // Keep the last real snapshot only during the first baseline
                // read on resume, without giving it a new timestamp.
                if (!(resumed && requested == lastPublished && latest &&
                      ((!next.cpu && latest->cpu) || (!next.download && latest->download))))
                    latest = next;
                lastPublished = requested;
                lock.unlock();
                if (notify) notify();
                lock.lock();
                wake.wait_until(lock, deadline, [&] { return stop || demand != requested; });
                if (stop) break;
            }
        } catch (...) {
            // A failed source never crashes the UI or leaks a PDH query. Clear
            // stale statistics and notify the owner to present unavailable.
            {
                std::lock_guard lock(mutex);
                latest.reset();
            }
            try { if (notify) notify(); } catch (...) {}
        }
        release();
        std::lock_guard lock(mutex);
        running = false;
    }
    std::function<void()> notify;
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::optional<performance::Snapshot> latest;
    PerformanceDemand demand = PerformanceDemand::All(), lastPublished;
    bool stop = false, running = false;
};
PerformanceMonitor::PerformanceMonitor(std::function<void()> notify) : state_(std::make_unique<State>(std::move(notify))) {}
PerformanceMonitor::~PerformanceMonitor() { Stop(); }
bool PerformanceMonitor::Start() {
    if (Running()) return true;
    Stop();
    std::lock_guard lock(state_->mutex);
    state_->stop = false;
    state_->running = true;
    try { state_->worker = std::thread([state = state_.get()] { state->Run(); }); }
    catch (...) { state_->running = false; return false; }
    return true;
}
void PerformanceMonitor::Stop() {
    {
        std::lock_guard lock(state_->mutex);
        state_->stop = true;
    }
    state_->wake.notify_all();
    if (state_->worker.joinable()) state_->worker.join();
    std::lock_guard lock(state_->mutex);
    state_->running = false;
    state_->latest.reset();
}
void PerformanceMonitor::SetActive(bool active) {
    SetDemand(active ? PerformanceDemand::All() : PerformanceDemand{});
}
void PerformanceMonitor::SetDemand(PerformanceDemand demand) {
    {
        std::lock_guard lock(state_->mutex);
        if (state_->demand == demand) return;
        state_->demand = demand;
    }
    state_->wake.notify_one();
}
bool PerformanceMonitor::Running() const {
    std::lock_guard lock(state_->mutex);
    return state_->running;
}
std::optional<performance::Snapshot> PerformanceMonitor::Latest() const {
    std::lock_guard lock(state_->mutex);
    return state_->latest;
}
}
