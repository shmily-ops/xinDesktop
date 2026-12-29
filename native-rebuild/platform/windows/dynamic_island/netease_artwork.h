#pragma once
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace lume::platform::windows {

// Blocking lookup for a worker only. Never searches by title on the network.
std::vector<std::uint8_t> NeteaseArtwork(std::wstring_view title, std::wstring_view artist, double duration);

// Called on the shared media thread until a matching result can be transferred
// into the existing single-track artwork cache. No dedicated polling thread.
class NeteaseArtworkReader {
public:
    std::vector<std::uint8_t> Read(std::wstring_view title, std::wstring_view artist, double duration);
private:
    struct Request;
    std::shared_ptr<Request> pending_;
};
}
