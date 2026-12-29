#pragma once
#include <windows.h>
#include "core/dynamic_island/island_model.h"
#include <optional>
#include <memory>
#include <cstdint>
#include <string_view>
#include <thread>

namespace lume::platform::windows {
class SystemMediaSession final {
public:
    SystemMediaSession();
    ~SystemMediaSession();
    SystemMediaSession(const SystemMediaSession&) = delete;
    SystemMediaSession& operator=(const SystemMediaSession&) = delete;
    std::optional<dynamic_island::Media> Snapshot();
    // UI notifications contain no pointers. Read the latest snapshot when received.
    void Watch(HWND window, UINT message);
    void Control(dynamic_island::Action, std::uint64_t session, std::string_view id);
    // Accepted for asynchronous dispatch. Views preview the target briefly;
    // confirmation always uses an independent reading from the actual player.
    bool Seek(std::uint64_t session, std::string_view id, double seconds);
    // Play or pause the exact session and track shown by the caller. The
    // returned snapshot includes the shared optimistic state immediately.
    std::optional<dynamic_island::Media> SetPlaying(std::uint64_t session,
        std::string_view id, bool playing);
private:
    struct Impl;
    // Shared with the worker so a WinRT call that never returns can be left
    // behind at shutdown instead of blocking the UI thread.
    std::shared_ptr<Impl> impl_;
    struct Worker;
    std::shared_ptr<Worker> worker_;
};
}
