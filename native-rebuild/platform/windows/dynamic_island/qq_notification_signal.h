#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <deque>

namespace lume::platform::windows {
// Optional wake-up for desktop builds that can read toasts but can't subscribe
// to NotificationChanged. Only the QQ timestamp is read; previews stay in WinRT.
class QQNotificationSignal final {
public:
    QQNotificationSignal() = default;
    ~QQNotificationSignal() { Close(); }
    QQNotificationSignal(const QQNotificationSignal&) = delete;
    QQNotificationSignal& operator=(const QQNotificationSignal&) = delete;
    void Close() {
        if (key_) RegCloseKey(key_);
        if (event_) CloseHandle(event_);
        key_ = nullptr; event_ = nullptr; last_ = 0;
    }
    HANDLE Handle() const { return event_; }
    bool Open(HKEY root, const wchar_t* path) {
        Close();
        if (RegOpenKeyExW(root, path, 0, KEY_NOTIFY | KEY_QUERY_VALUE, &key_) != ERROR_SUCCESS) return false;
        event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event_ || !Arm()) { Close(); return false; }
        last_ = Read(); // Never replay an old alert on startup or re-enable.
        return true;
    }
    std::int64_t Consume() {
        if (!key_ || !Arm()) { Close(); return 0; }
        const auto current = Read();
        if (current <= last_) return 0;
        last_ = current;
        DWORD enabled = 1, bytes = sizeof(enabled);
        if (RegGetValueW(key_, nullptr, L"Enabled", RRF_RT_REG_DWORD, nullptr, &enabled, &bytes) == ERROR_SUCCESS && !enabled)
            return 0;
        return current;
    }
private:
    bool Arm() const {
        return RegNotifyChangeKeyValue(key_, FALSE, REG_NOTIFY_CHANGE_LAST_SET, event_, TRUE) == ERROR_SUCCESS;
    }
    std::int64_t Read() const {
        std::int64_t stamp = 0;
        DWORD bytes = sizeof(stamp);
        return RegGetValueW(key_, nullptr, L"LastNotificationAddedTime", RRF_RT_REG_QWORD, nullptr, &stamp, &bytes) == ERROR_SUCCESS
            && bytes == sizeof(stamp) && stamp > 0 ? stamp : 0;
    }
    HKEY key_ = nullptr;
    HANDLE event_ = nullptr;
    std::int64_t last_ = 0;
};

// Windows records the add time and the toast creation time independently.
// Pair each signal once, in either order, without suppressing adjacent messages.
class QQNotificationPairs {
public:
    std::int64_t Signal(std::int64_t time) { return Match(time, previews_, signals_); }
    std::int64_t Preview(std::int64_t time) { return Match(time, signals_, previews_); }
private:
    using Times = std::deque<std::int64_t>;
    static std::int64_t Match(std::int64_t time, Times& other, Times& own) {
        if (time <= 0) return 0;
        constexpr std::int64_t tolerance = 10000000; // one second in FILETIME ticks
        auto best = other.end();
        auto distance = tolerance + 1;
        for (auto it = other.begin(); it != other.end(); ++it) {
            const auto delta = std::max(time, *it) - std::min(time, *it);
            if (delta < distance) { best = it; distance = delta; }
        }
        if (best != other.end()) {
            const auto found = *best;
            other.erase(best);
            return found;
        }
        if (own.size() == 32) own.pop_front();
        own.push_back(time);
        return 0;
    }
    Times signals_, previews_;
};
}
