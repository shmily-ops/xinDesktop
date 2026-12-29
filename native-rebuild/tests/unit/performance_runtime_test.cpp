#include "platform/windows/performance/performance_monitor.h"
#include "platform/windows/performance/performance_sampler.h"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <mutex>

using namespace lume::platform::windows;
namespace {
void Expect(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
}
int main() {
    constexpr PerformanceDemand cpuOnly{true, false, false, false};
    constexpr PerformanceDemand memoryOnly{false, true, false, false};
    {
        PerformanceSampler sampler;
        const auto sample = sampler.Read();
        Expect(sample.totalMemory > 0 && sample.freeMemory <= sample.totalMemory,
            "reads real physical memory without Node or WMI");
        Expect(sample.cpu && sample.cpu->processors > 0 && sample.cpu->total >= sample.cpu->idle,
            "reads real CPU counters");
        Expect(sample.monotonicMillis > 0, "timestamps are monotonic");
        const auto cpu = sampler.Read(cpuOnly);
        Expect(cpu.cpu && !cpu.totalMemory && !cpu.freeMemory && !cpu.interfaces && !cpu.engines,
            "CPU-only reads skip memory, network and GPU");
        const auto memory = sampler.Read(memoryOnly);
        Expect(memory.totalMemory && !memory.cpu && !memory.interfaces && !memory.engines,
            "memory-only reads skip CPU, network and GPU");
        const auto idle = sampler.Read({});
        Expect(!idle.cpu && !idle.totalMemory && !idle.freeMemory && !idle.interfaces && !idle.engines,
            "empty demand reads no counters");
    }
    std::atomic<unsigned> calls{0}, memoryCalls{0};
    std::mutex mutex;
    std::condition_variable changed;
    auto notify = [&](std::atomic<unsigned>& counter) {
        {
            std::lock_guard lock(mutex);
            ++counter;
        }
        changed.notify_all();
    };
    auto await = [&](auto ready) {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(10), ready);
    };
    PerformanceMonitor monitor([&] { notify(calls); });
    Expect(!monitor.Running() && !monitor.Latest(), "construction has no active sampling");
    Expect(monitor.Start() && monitor.Start(), "start is idempotent");
    Expect(await([&] { return calls >= 2; }), "asynchronous sampling publishes first and delta samples");
    const auto second = monitor.Latest();
    Expect(second && second->memory && second->cpu && *second->cpu >= 0 && *second->cpu <= 100,
        "live second sample includes valid CPU and memory");
    monitor.Stop();
    Expect(!monitor.Running() && !monitor.Latest(), "stop clears worker and stale sample");
    const unsigned stopped = calls;
    PerformanceMonitor memoryMonitor([&] { notify(memoryCalls); });
    memoryMonitor.SetDemand(memoryOnly);
    Expect(memoryMonitor.Start() && await([&] { return memoryCalls >= 2; }),
        "a second monitor samples while the first is stopped");
    Expect(calls == stopped, "no samples or notifications after stop");
    monitor.SetDemand({});
    Expect(monitor.Start(), "a monitor can start paused");
    const unsigned beforePause = memoryCalls;
    Expect(await([&] { return memoryCalls > beforePause; }) && !monitor.Latest() && calls == stopped,
        "a paused subscriber receives no snapshot or notification");
    monitor.SetDemand(cpuOnly);
    Expect(await([&] {
        const auto cpu = monitor.Latest();
        const auto memory = memoryMonitor.Latest();
        return cpu && cpu->cpu && memory && memory->memory && memory->monotonicMillis >= cpu->monotonicMillis;
    }), "both subscriptions populate their requested metrics");
    const auto cpu = monitor.Latest();
    const auto memory = memoryMonitor.Latest();
    Expect(cpu && !cpu->memory && !cpu->totalMemory && !cpu->usedMemory && !cpu->download &&
        !cpu->upload && !cpu->gpu, "the CPU subscriber does not inherit other metrics");
    Expect(memory && memory->totalMemory && !memory->cpu && !memory->download && !memory->upload &&
        !memory->gpu, "the memory subscriber does not inherit other metrics");
    monitor.SetDemand({});
    const auto paused = monitor.Latest();
    const unsigned beforeResume = memoryCalls;
    Expect(await([&] { return memoryCalls > beforeResume; }), "another subscriber keeps sampling");
    const auto retained = monitor.Latest();
    Expect(paused && retained && retained->monotonicMillis == paused->monotonicMillis,
        "pause preserves the last snapshot without changing its timestamp");
    monitor.SetDemand(cpuOnly);
    Expect(await([&] {
        const auto resumed = monitor.Latest();
        return resumed && resumed->cpu && resumed->monotonicMillis > paused->monotonicMillis;
    }), "resuming restores fresh CPU deltas");
    monitor.Stop();
    memoryMonitor.Stop();
    Expect(!monitor.Latest() && !memoryMonitor.Latest(), "stopping clears both subscribers");
    monitor.SetActive(true);
    DWORD handlesBefore = 0, handlesAfter = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handlesBefore);
    for (unsigned i = 0; i < 8; ++i) {
        const unsigned before = calls;
        Expect(monitor.Start() && await([&] { return calls > before; }), "re-enable restarts sampler");
        monitor.Stop();
    }
    GetProcessHandleCount(GetCurrentProcess(), &handlesAfter);
    Expect(handlesAfter <= handlesBefore + 2, "repeated enable/disable does not retain native handles");
    monitor.Stop();
    std::cout << "performance runtime passed; handle delta "
              << static_cast<long>(handlesAfter) - static_cast<long>(handlesBefore) << '\n';
}
