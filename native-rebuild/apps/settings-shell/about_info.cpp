#include "apps/settings-shell/about_info.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <cwctype>
#include <limits>
#include <string_view>

namespace lume::remake {
namespace {
constexpr wchar_t WindowsCurrentVersionKey[] =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
constexpr wchar_t ProcessorKey[] =
    L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
constexpr std::size_t MaxRegistryStringChars = 512;
constexpr std::size_t MaxComputerNameChars = 256;

std::wstring RegistryString(HKEY root, const wchar_t* key, const wchar_t* name) {
    std::array<wchar_t, MaxRegistryStringChars> buffer{};
    DWORD byteCount = static_cast<DWORD>(sizeof(buffer));
    DWORD type = 0;
    const LSTATUS status = RegGetValueW(
        root, key, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
        &type, buffer.data(), &byteCount);
    if (status != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) ||
        byteCount < sizeof(wchar_t) ||
        byteCount > sizeof(buffer) ||
        byteCount % sizeof(wchar_t) != 0) {
        return {};
    }

    const auto returnedChars = byteCount / sizeof(wchar_t);
    const auto terminator = std::find(buffer.begin(), buffer.begin() + returnedChars, L'\0');
    if (terminator == buffer.begin() + returnedChars) return {};
    return std::wstring(buffer.begin(), terminator);
}

DWORD RegistryDword(HKEY root, const wchar_t* key, const wchar_t* name, DWORD fallback = 0) {
    DWORD value = fallback;
    DWORD byteCount = sizeof(value);
    DWORD type = 0;
    if (RegGetValueW(root, key, name, RRF_RT_REG_DWORD, &type, &value, &byteCount) != ERROR_SUCCESS ||
        type != REG_DWORD || byteCount != sizeof(value)) {
        return fallback;
    }
    return value;
}

std::wstring NormalizeWhitespace(std::wstring_view value) {
    std::wstring result;
    result.reserve(value.size());
    bool pendingSpace = false;
    for (wchar_t ch : value) {
        if (std::iswspace(static_cast<wint_t>(ch))) {
            pendingSpace = !result.empty();
            continue;
        }
        if (pendingSpace) result.push_back(L' ');
        result.push_back(ch);
        pendingSpace = false;
    }
    return result;
}

std::wstring JoinParts(const std::wstring& first, const std::wstring& second) {
    if (first.empty()) return second;
    if (second.empty()) return first;
    return first + L" " + second;
}

std::wstring WindowsBuildString() {
    const auto rawBuild = NormalizeWhitespace(RegistryString(
        HKEY_LOCAL_MACHINE, WindowsCurrentVersionKey, L"CurrentBuild"));
    if (rawBuild.empty()) return {};

    unsigned long build = 0;
    for (wchar_t ch : rawBuild) {
        if (ch < L'0' || ch > L'9') return {};
        const unsigned digit = static_cast<unsigned>(ch - L'0');
        if (build > (std::numeric_limits<unsigned long>::max() - digit) / 10) return {};
        build = build * 10 + digit;
    }

    return std::to_wstring(build) + L"." +
        std::to_wstring(RegistryDword(HKEY_LOCAL_MACHINE, WindowsCurrentVersionKey, L"UBR"));
}

std::wstring ReadPrimaryDisplayAdapter() {
    for (DWORD index = 0; index < 64; ++index) {
        DISPLAY_DEVICEW device{};
        device.cb = sizeof(device);
        if (!EnumDisplayDevicesW(nullptr, index, &device, 0)) break;
        if ((device.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) == 0) continue;
        return NormalizeWhitespace(device.DeviceString);
    }
    return {};
}

std::wstring ReadInstalledMemory() {
    ULONGLONG kilobytes = 0;
    if (!GetPhysicallyInstalledSystemMemory(&kilobytes)) return {};
    const ULONGLONG gigabytes =
        (kilobytes + 512ull * 1024ull) / (1024ull * 1024ull);
    if (gigabytes == 0) return {};
    return std::to_wstring(gigabytes) + L" GB";
}

std::wstring ReadComputerName() {
    std::array<wchar_t, MaxComputerNameChars> buffer{};
    DWORD chars = static_cast<DWORD>(buffer.size());
    if (!GetComputerNameExW(ComputerNameDnsHostname, buffer.data(), &chars) ||
        chars == 0 || chars > buffer.size()) {
        return {};
    }
    return NormalizeWhitespace(std::wstring_view(buffer.data(), chars));
}
}  // namespace

AboutInfo ReadAboutInfo() {
    AboutInfo info;
    info.computer = ReadComputerName();
    info.cpu = NormalizeWhitespace(
        RegistryString(HKEY_LOCAL_MACHINE, ProcessorKey, L"ProcessorNameString"));
    info.ram = ReadInstalledMemory();
    info.gpu = ReadPrimaryDisplayAdapter();

    auto product = NormalizeWhitespace(
        RegistryString(HKEY_LOCAL_MACHINE, WindowsCurrentVersionKey, L"ProductName"));
    const auto displayVersion = NormalizeWhitespace(
        RegistryString(HKEY_LOCAL_MACHINE, WindowsCurrentVersionKey, L"DisplayVersion"));
    const auto build = WindowsBuildString();
    const auto separator = build.find(L'.');
    unsigned long buildNumber = 0;
    bool validBuild = separator != std::wstring::npos && separator > 0;
    for (std::size_t i = 0; validBuild && i < separator; ++i) {
        const wchar_t ch = build[i];
        if (ch < L'0' || ch > L'9') {
            validBuild = false;
            break;
        }
        const unsigned digit = static_cast<unsigned>(ch - L'0');
        if (buildNumber > (std::numeric_limits<unsigned long>::max() - digit) / 10) {
            validBuild = false;
            break;
        }
        buildNumber = buildNumber * 10 + digit;
    }
    if (validBuild && buildNumber >= 22000 && product.rfind(L"Windows 10", 0) == 0)
        product.replace(0, 10, L"Windows 11");
    info.windows = JoinParts(product, displayVersion);
    info.build = build;
    return info;
}

}  // namespace lume::remake
