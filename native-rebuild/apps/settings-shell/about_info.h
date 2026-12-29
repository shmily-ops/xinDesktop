#pragma once

#include <string>

namespace lume::remake {

struct AboutInfo {
    std::wstring computer;
    std::wstring cpu;
    std::wstring ram;
    std::wstring gpu;
    std::wstring windows;
    std::wstring build;
};

AboutInfo ReadAboutInfo();

}  // namespace lume::remake
