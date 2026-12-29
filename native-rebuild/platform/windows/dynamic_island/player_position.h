#pragma once
#include "platform/windows/dynamic_island/domestic_player.h"
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace lume::platform::windows {

// Keep UI Automation on a separate worker so a stalled client cannot stall
// the SMTC reader or the desktop. Only inspect the selected player's HWND.
class PlayerPosition final {
public:
    struct Reading {
        double position = 0, duration = 0;
        bool advancing = false, canSeek = false;
        bool percentage = false; // position/100 is a fraction, never a clock
    };
    PlayerPosition();
    ~PlayerPosition();
    PlayerPosition(const PlayerPosition&) = delete;
    PlayerPosition& operator=(const PlayerPosition&) = delete;
    std::optional<Reading> Read(const DomesticPlayer& player);
    bool Seek(const DomesticPlayer& player, double seconds, double duration);
private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
    std::thread worker_;
};

}  // namespace lume::platform::windows
