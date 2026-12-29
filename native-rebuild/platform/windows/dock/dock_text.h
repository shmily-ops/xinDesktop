#pragma once
#include <atomic>
#include <string_view>

namespace lume::platform::windows::dock_ui {
enum class Locale { Simplified, Traditional, English };
inline std::atomic<Locale> locale{Locale::Simplified};

inline void SetLanguage(std::string_view language) {
    locale.store(language == "en" ? Locale::English :
        language == "zh-TW" ? Locale::Traditional : Locale::Simplified,
        std::memory_order_relaxed);
}
inline std::string_view Language() {
    const auto value = locale.load(std::memory_order_relaxed);
    return value == Locale::English ? "en" :
        value == Locale::Traditional ? "zh-TW" : "zh-CN";
}
inline bool English() { return locale.load(std::memory_order_relaxed) == Locale::English; }
inline const wchar_t* Text(const wchar_t* simplified, const wchar_t* traditional, const wchar_t* english) {
    const auto value = locale.load(std::memory_order_relaxed);
    return value == Locale::English ? english : value == Locale::Traditional ? traditional : simplified;
}
}
