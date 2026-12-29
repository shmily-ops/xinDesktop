#pragma once
#include "platform/windows/dynamic_island/domestic_player.h"
#include <memory>

namespace lume::platform::windows {
// Compatibility with the 64-bit desktop player's own clock. No system-wide
// hooks or persistent changes. An unknown build is still a metadata source.
class NeteaseTransport {
public:
    struct Clock {
        double position = 0, duration = 0;
        bool playing = false, seekable = false;
    };
    std::optional<Clock> Read(const DomesticPlayer&);
    bool Seek(const DomesticPlayer&, double seconds, double duration);
private:
    struct Client;
    std::shared_ptr<Client> client_;
};
}
