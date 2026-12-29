#pragma once
#include "core/clock/clock_controller.h"
#include "core/widget/widget_service.h"
#include "platform/windows/clock/native_clock_window.h"

namespace lume::platform::windows {
class NativeClockRuntime final : public clock::IClockRuntime {
public:
    NativeClockRuntime(HINSTANCE instance, std::function<void(clock::Action)> handler);
    ~NativeClockRuntime() override { Shutdown(); }
    bool Apply(bool enabled, clock::Style style, const clock::Appearance& appearance) override;
    bool IsRunning() const override;
    HWND Handle() const { return surface_ ? surface_->Handle() : nullptr; }
    POINT CurrentPosition() const {
        return surface_ ? surface_->CurrentPosition() : POINT{appearance_.x, appearance_.y};
    }
    // Whose glass settings and corner radius the time widget uses.
    void SetGlassScope(uint32_t scope) { glassScope_ = scope; if (surface_) surface_->SetGlassScope(scope); }
    void Center() override;
    void CenterHorizontally() override;
    void SetWeather(clock::Weather value) { weather_=std::move(value);if(surface_)surface_->SetWeather(weather_); }
    void Shutdown() override;
private:
    widget::WidgetRegistry registry_;
    widget::WidgetService widgets_{registry_};
    NativeClockWindow* surface_ = nullptr;
    clock::Style style_ = clock::Style::Welfare;
    clock::Appearance appearance_;
    clock::Weather weather_;
    uint32_t glassScope_ = 12;  // glass_scope::Clock
};
}
