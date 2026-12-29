#include "platform/windows/material/glass-interaction.h"
#include "apps/settings-shell/wallpaper/visible_image_cache.h"
#include "platform/windows/organizer/organizer_icons.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
using namespace lume::platform::windows;
namespace {
void Check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

// Reference recurrence from the upstream 1.2.0 spring, without the rest shortcut.
void CheckMotionParity() {
    for (int hz : {60, 90, 120, 144, 165, 240}) {
        lume_glass::InteractionSpring actual;
        float value = 0, velocity = 0;
        for (int i = 0; i < 12000; ++i) {
            const float target = i % 400 < 150 ? 0.f : i % 400 < 330 ? 1.f : std::sin(i * .05f);
            const float dt = i % 73 ? 1.f / static_cast<float>(hz) : 0.f;
            const float before = value, offset = value - target;
            const float c = velocity + 24.f * offset;
            const float decay = std::exp(-24.f * dt);
            value = target + (offset + c * dt) * decay;
            velocity = (velocity - 24.f * c * dt) * decay;
            if (std::abs(value - target) < .0001f && std::abs(velocity) < .002f) {
                value = target;
                velocity = 0;
            }
            const bool changed = value != before || value != target || velocity != 0;
            Check(actual.Step(target, dt) == changed && actual.value == value && actual.velocity == velocity,
                  "spring diverged from upstream");
        }
    }
}

void CheckSpring() {
    lume_glass::InteractionSpring spring;
    Check(!spring.Step(0.f, 1.f / 144.f), "stationary spring");
    Check(spring.Step(1.f, 0.f), "retarget at zero elapsed time");
    spring = {1.f, .1f};
    Check(spring.Step(1.f, 1.f / 144.f), "velocity at target must continue");
    for (int i = 0; i < 300; ++i) spring.Step(1.f, 1.f / 144.f);
    Check(spring.value == 1.f && spring.velocity == 0.f && !spring.Step(1.f, .01f), "exact rest");
}

void CheckImageCache() {
    lume::remake::VisibleImageCache<int, std::shared_ptr<int>> cache;
    int uploads = 0, targetA = 0, targetB = 0;
    auto source = std::make_shared<const int>(1);
    const auto upload = [&] { return std::make_shared<int>(++uploads); };
    std::weak_ptr<int> first;
    for (int i = 0; i < 100; ++i) {
        cache.Begin(&targetA);
        first = cache.Get(source, 1024, upload);
        cache.End();
    }
    Check(uploads == 1 && !first.expired(), "unchanged image uploads once");
    cache.Begin(&targetB);
    Check(first.expired(), "target change releases old brush");
    Check(!cache.Get(source, 1024, [] { return std::shared_ptr<int>{}; }), "failed upload");
    first = cache.Get(source, 1024, upload);
    Check(uploads == 2, "failed uploads must retry");
    cache.End();
    cache.Begin(&targetB);
    cache.End();
    Check(first.expired(), "offscreen brush released");
    cache.Begin(&targetB);
    first = cache.Get(source, cache.Budget + 1, upload);
    Check(first.expired() && uploads == 3, "oversized image rendered without retention");
    first = cache.Get(source, 1024, upload);
    source.reset();
    cache.End();
    Check(first.expired(), "cache must not retain decoded pixels");
}

void WaitForBatch() {
    const auto until = std::chrono::steady_clock::now() + 3s;
    while (OrganizerIconCache::ActiveWorkers()) {
        Check(std::chrono::steady_clock::now() < until, "icon worker did not exit");
        std::this_thread::sleep_for(5ms);
    }
}

void CheckRecovery() {
    const std::wstring stable = L"C:\\stable.exe", delayed = L"C:\\delayed.exe";
    std::atomic<unsigned> stableLoads{0}, delayedLoads{0};
    OrganizerIconCache cache([&](const std::wstring& path, const std::atomic_bool&, unsigned) {
        if (path == stable) ++stableLoads;
        else if (++delayedLoads <= 2) return std::shared_ptr<WidgetBitmap>{};
        auto image = std::make_shared<WidgetBitmap>();
        image->width = image->height = 1;
        image->pixels.push_back(0xffffffffu);
        return image;
    }, true);
    Check(cache.SetPaths({stable, delayed}, {}), "initial icon request");
    WaitForBatch();
    Check(cache.Find(stable) && !cache.Find(delayed) && delayedLoads == 2, "first recovery batch");
    for (int i = 0; i < 1000; ++i) Check(cache.RetryMissing(), "early poll");
    WaitForBatch();
    Check(stableLoads == 1 && delayedLoads == 2, "no premature or redundant reads");
    cache.Suspend();
    Check(cache.SetPaths({delayed, stable}, {}), "restore cached retry deadline");
    const auto until = std::chrono::steady_clock::now() + 8s;
    while (!cache.Find(delayed)) {
        Check(std::chrono::steady_clock::now() < until, "delayed icon recovery");
        Check(cache.RetryMissing(), "retry rejected");
        std::this_thread::sleep_for(20ms);
    }
    WaitForBatch();
    Check(stableLoads == 1 && delayedLoads == 3, "retry only missing icon");
    Check(cache.Invalidate({stable}), "explicit invalidation");
    WaitForBatch();
    Check(stableLoads == 2 && delayedLoads == 3, "refresh only invalidated path");
    Check(cache.SetPaths({stable, delayed}, {}, 128), "DPI change");
    WaitForBatch();
    Check(stableLoads == 3 && delayedLoads == 4, "DPI refresh");
    cache.Stop();
    Check(cache.CachedPaths() == 0, "full shutdown releases bitmaps");
}
} // namespace

int main() {
    try { CheckMotionParity(); CheckSpring(); CheckImageCache(); CheckRecovery(); }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << "local idle tests passed\n";
}
