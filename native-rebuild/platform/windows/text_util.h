#pragma once
#include <windows.h>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// Strict UTF-8 <-> UTF-16 conversion: invalid input (unpaired surrogates,
// malformed UTF-8) fails instead of producing replacement characters.
// TryUtf8/TryWide return std::nullopt on failure so callers handling paths or
// persisted data can reject the bad value explicitly; Utf8/Wide remain the
// display-text convenience wrappers (empty on failure). Copies that differ on
// purpose (length limits, throwing on failure, control character filtering,
// lenient decoding) keep their own helpers.
namespace lume::text {

inline std::optional<std::string> TryUtf8(std::wstring_view value) {
    if (value.empty()) return std::string{};
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return std::nullopt;
    std::string result(static_cast<std::size_t>(bytes), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), result.data(), bytes, nullptr, nullptr) != bytes)
        return std::nullopt;
    return result;
}

inline std::optional<std::wstring> TryWide(std::string_view value) {
    if (value.empty()) return std::wstring{};
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    if (chars <= 0) return std::nullopt;
    std::wstring result(static_cast<std::size_t>(chars), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), result.data(), chars) != chars)
        return std::nullopt;
    return result;
}

inline std::string Utf8(std::wstring_view value) {
    auto result = TryUtf8(value);
    return result ? std::move(*result) : std::string{};
}

inline std::wstring Wide(std::string_view value) {
    auto result = TryWide(value);
    return result ? std::move(*result) : std::wstring{};
}

}  // namespace lume::text
