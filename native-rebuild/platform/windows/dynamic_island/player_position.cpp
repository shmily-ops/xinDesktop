#include "platform/windows/dynamic_island/player_position.h"
#include "platform/windows/dynamic_island/media_timeline.h"
#include "platform/windows/dynamic_island/player_accessibility.h"
#include "platform/windows/dynamic_island/player_msaa.h"
#include <ole2.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <chrono>
#include <condition_variable>
#include <cwctype>
#include <functional>
#include <mutex>
#include <utility>

namespace lume::platform::windows {
namespace {
using Microsoft::WRL::ComPtr;
using Element = ComPtr<IUIAutomationElement>;
std::wstring Name(const Element& element) {
    BSTR name = nullptr;
    if (!element || FAILED(element->get_CurrentName(&name)) || !name) return {};
    std::wstring result(name, SysStringLen(name));
    SysFreeString(name);
    return result;
}
bool Same(const DomesticPlayer& a, const DomesticPlayer& b) {
    return a.window == b.window && a.pid == b.pid && a.processStarted == b.processStarted &&
        a.app == b.app && a.title == b.title && a.artist == b.artist;
}
// Do not pair adjacent durations in a playlist. QQ Music places both clocks
// in the same small transport group, with the progress control in between.
Element Between(IUIAutomation* uia, const Element& first, const Element& last) {
    ComPtr<IUIAutomationTreeWalker> tree;
    Element parent, left, middle, right, extra;
    BOOL same = FALSE;
    if (FAILED(uia->get_ControlViewWalker(&tree)) || !tree ||
        FAILED(tree->GetParentElement(first.Get(), &parent)) || !parent ||
        FAILED(tree->GetFirstChildElement(parent.Get(), &left)) || !left ||
        FAILED(uia->CompareElements(left.Get(), first.Get(), &same)) || !same ||
        FAILED(tree->GetNextSiblingElement(left.Get(), &middle)) || !middle ||
        FAILED(tree->GetNextSiblingElement(middle.Get(), &right)) || !right ||
        FAILED(uia->CompareElements(right.Get(), last.Get(), &same)) || !same ||
        FAILED(tree->GetNextSiblingElement(right.Get(), &extra)) || extra) return {};
    RECT a{}, b{}, c{};
    if (FAILED(left->get_CurrentBoundingRectangle(&a)) || FAILED(middle->get_CurrentBoundingRectangle(&b)) ||
        FAILED(right->get_CurrentBoundingRectangle(&c)) || b.right - b.left < 40 ||
        b.left < a.left || b.right > c.right || a.bottom < c.top || c.bottom < a.top) return {};
    return middle;
}
struct Bar {
    Element elapsed, length, slider;
    ComPtr<IUIAutomationValuePattern> display;
    bool paired = false;
    MediaTimelineReading Time() const {
        if (display) {
            BSTR value = nullptr;
            if (FAILED(display->get_CurrentValue(&value)) || !value) return {};
            const auto reading = PlayerClocks(std::wstring_view(value, SysStringLen(value)));
            SysFreeString(value);
            return reading;
        }
        const auto text = Name(elapsed);
        return length ? PlayerClocks(text, Name(length)) : PlayerClocks(text);
    }
    bool Range(const DomesticPlayer& player, MediaTimelineReading time, std::optional<double> seek = {},
               const std::function<bool()>& active = {}) const {
        BOOL enabled = FALSE, readOnly = TRUE;
        ComPtr<IUIAutomationRangeValuePattern> pattern;
        double low = 0, high = 0, current = 0;
        int pid = 0;
        BOOL offscreen = TRUE;
        if (!slider || FAILED(slider->get_CurrentProcessId(&pid)) || static_cast<DWORD>(pid) != player.pid ||
            FAILED(slider->get_CurrentIsOffscreen(&offscreen)) || offscreen ||
            FAILED(slider->get_CurrentIsEnabled(&enabled)) || !enabled ||
            FAILED(slider->GetCurrentPatternAs(UIA_RangeValuePatternId, IID_PPV_ARGS(&pattern))) || !pattern ||
            FAILED(pattern->get_CurrentIsReadOnly(&readOnly)) || readOnly ||
            FAILED(pattern->get_CurrentMinimum(&low)) || FAILED(pattern->get_CurrentMaximum(&high)) ||
            FAILED(pattern->get_CurrentValue(&current))) return false;
        auto label = Name(slider);
        if (paired && label.empty()) label = L"seek";
        for (auto& c : label) c = static_cast<wchar_t>(std::towlower(c));
        const auto value = PlayerSliderValue(label, true, low, high, current, time, seek.value_or(time.position));
        if (!value) return false;
        return !seek || (StillCurrent(player) && active && active() && SUCCEEDED(pattern->SetValue(*value)));
    }
    bool Locate(IUIAutomation* uia, const DomesticPlayer& player) {
        Element root;
        if (FAILED(uia->ElementFromHandle(player.window, &root)) || !root) return false;
        ComPtr<IUIAutomationCondition> texts, sliders, either;
        VARIANT type{}; type.vt = VT_I4; type.lVal = UIA_TextControlTypeId;
        if (FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &texts))) return false;
        type.lVal = UIA_SliderControlTypeId;
        if (FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &sliders)) ||
            FAILED(uia->CreateOrCondition(texts.Get(), sliders.Get(), &either))) return false;
        ComPtr<IUIAutomationElementArray> elements;
        int count = 0;
        if (FAILED(root->FindAll(TreeScope_Descendants, either.Get(), &elements)) || !elements ||
            FAILED(elements->get_Length(&count)) || count > 1024) return false;
        if (!count && SamePlayerApp(player.app, "cloudmusic.exe")) RequestPlayerAccessibility(player.window);
        std::vector<Element> ranges;
        Element previous, first, second;
        std::wstring last;
        for (int i = 0; i < count; ++i) {
            Element element;
            CONTROLTYPEID control = 0;
            if (FAILED(elements->GetElement(i, &element)) || !element || FAILED(element->get_CurrentControlType(&control))) continue;
            if (control == UIA_SliderControlTypeId) { ranges.push_back(element); continue; }
            const auto text = Name(element);
            if (PlayerClocks(text).known) {
                if (elapsed) return false; // ambiguous players, e.g. two simultaneous videos
                elapsed = element;
            } else if (previous && !text.empty() && PlayerClocks(last, text).known) {
                if (auto middle = Between(uia, previous, element)) {
                    if (first) return false;
                    first = previous;
                    second = element;
                    slider = std::move(middle);
                }
            }
            previous = element;
            last = text;
        }
        if (elapsed && first) return false;
        if (!elapsed) { elapsed = first; length = second; }
        if (!elapsed && player.app == "kugou.exe") {
            for (const auto& range : ranges) {
                auto label = Name(range);
                for (auto& c : label) c = static_cast<wchar_t>(std::towlower(c));
                if (!PlayerSliderName(label)) continue;
                ComPtr<IUIAutomationValuePattern> value;
                if (FAILED(range->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&value))) || !value) continue;
                if (display) return false;
                display = value;
                if (Time().known) slider = range;
                else display.Reset();
            }
            return display != nullptr;
        }
        const auto time = Time();
        if (!time.known) return false;
        if (first) { paired = SamePlayerApp(player.app, "qqmusic.exe"); return true; }
        Element match;
        for (const auto& range : ranges) {
            slider = range;
            if (!Range(player, time)) continue;
            if (match) { match.Reset(); break; }
            match = range;
        }
        slider = match;
        return true;
    }
};
} // namespace

struct PlayerPosition::Impl {
    std::mutex mutex;
    std::condition_variable wake;
    bool stop = false, done = false, changed = false;
    ULONGLONG requested = 0, sampled = 0;
    DomesticPlayer wanted;
    std::optional<Reading> reading;
    struct SeekRequest { double position, duration; ULONGLONG tick; };
    std::optional<SeekRequest> pending;

    void Poll() {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        ComPtr<IUIAutomation> uia;
        if (FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))))
            CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia));
        ComPtr<IUIAutomation2> timed;
        if (uia && SUCCEEDED(uia.As(&timed))) {
            timed->put_ConnectionTimeout(800);
            timed->put_TransactionTimeout(800);
        }
        DomesticPlayer tracked;
        Bar bar;
        PlayerMsaa native;
        ULONGLONG retry = 0, advanced = 0, changedAt = 0;
        int previous = -1;
        for (;;) {
            DomesticPlayer player;
            std::optional<SeekRequest> seek;
            {
                std::unique_lock lock(mutex);
                wake.wait_for(lock, std::chrono::milliseconds(350), [this] { return stop || changed || pending; });
                if (stop) return;
                changed = false;
                if (GetTickCount64() - requested < 3000) player = wanted;
                seek = std::exchange(pending, std::nullopt);
            }
            if (!Same(tracked, player) || tracked.duration != player.duration) {
                tracked = player;
                bar = {}; native = {}; previous = -1; advanced = retry = 0;
            }
            if (!player.window || GetTickCount64() < retry) continue;
            MediaTimelineReading time;
            if (StillCurrent(player)) {
                if (!bar.elapsed && !bar.display && !native.Found()) {
                    if (!native.Locate(player) || !native.Time(player.duration).known) {
                        native = {};
                        if (!uia || !bar.Locate(uia.Get(), player)) bar = {};
                    }
                }
                time = native.Found() ? native.Time(player.duration) : bar.Time();
            }
            const auto tick = GetTickCount64();
            if (!time.known) {
                bar = {}; native = {}; retry = tick + 5000; previous = -1; advanced = 0;
                std::lock_guard lock(mutex);
                if (Same(player, wanted)) reading.reset();
                continue;
            }
            if (seek && tick - seek->tick < 1500 && time.duration == seek->duration) {
                const auto active = [&] {
                    std::lock_guard lock(mutex);
                    return !stop && !pending && Same(player, wanted) && player.duration == wanted.duration &&
                        GetTickCount64() - seek->tick < 1500;
                };
                if (native.Found() ? native.Seek(player, seek->position, seek->duration, active)
                                   : bar.Range(player, time, seek->position, active)) continue;
            }
            const int second = static_cast<int>(time.position);
            if (second != previous) changedAt = tick;
            if (previous >= 0 && second > previous && second <= previous + 2) advanced = tick;
            else if (second != previous) advanced = 0;
            previous = second;
            Reading result{time.position, time.duration, advanced && tick - advanced < 1600,
                native.Found() ? native.CanSeek(player.window) : bar.Range(player, time),
                native.PercentSlider() && !(player.duration > 0)};
            std::lock_guard lock(mutex);
            if (Same(player, wanted) && player.duration == wanted.duration) {
                if (!native.Found() && wanted.audible && tick - changedAt > 3000) {
                    // Hidden CEF labels can remain stuck at the last hover value.
                    reading.reset(); bar = {}; retry = tick + 5000;
                } else { reading = result; sampled = tick; }
            }
        }
    }
};
PlayerPosition::PlayerPosition() : impl_(std::make_shared<Impl>()) {
    worker_ = std::thread([state = impl_] {
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
            try { state->Poll(); } catch (...) {}
            CoUninitialize();
        }
        std::lock_guard lock(state->mutex);
        state->done = true;
        state->wake.notify_all();
    });
}
PlayerPosition::~PlayerPosition() {
    std::unique_lock lock(impl_->mutex);
    impl_->stop = true;
    impl_->wake.notify_all();
    const bool finished = impl_->wake.wait_for(lock, std::chrono::milliseconds(300), [this] { return impl_->done; });
    lock.unlock();
    if (finished) worker_.join();
    else worker_.detach();
}
std::optional<PlayerPosition::Reading> PlayerPosition::Read(const DomesticPlayer& player) {
    std::lock_guard lock(impl_->mutex);
    const auto now = GetTickCount64();
    if (!Same(player, impl_->wanted) || player.duration != impl_->wanted.duration || now - impl_->requested >= 3000) {
        impl_->wanted = player;
        impl_->reading.reset(); impl_->pending.reset(); impl_->changed = true;
        impl_->wake.notify_one();
    }
    impl_->wanted.audible = player.audible;
    impl_->requested = now;
    return now - impl_->sampled < 1500 ? impl_->reading : std::nullopt;
}
bool PlayerPosition::Seek(const DomesticPlayer& player, double seconds, double duration) {
    std::lock_guard lock(impl_->mutex);
    const auto now = GetTickCount64();
    if (!Same(player, impl_->wanted) || player.duration != impl_->wanted.duration ||
        !impl_->reading || !impl_->reading->canSeek ||
        now - impl_->sampled >= 1500 || impl_->reading->duration != duration ||
        !std::isfinite(seconds) || seconds < 0 || seconds > duration) return false;
    impl_->pending = Impl::SeekRequest{seconds, duration, now};
    impl_->wake.notify_one();
    return true;
}
} // namespace lume::platform::windows
