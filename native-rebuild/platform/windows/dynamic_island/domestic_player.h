#pragma once
#include <windows.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lume::platform::windows {
struct DomesticPlayer {
    HWND window{};
    DWORD pid{};
    std::string app;
    std::wstring title, artist;
    // A non-zero peak is positive evidence, not a playback-state contract.
    bool audible = false;
    double duration = 0; // Seconds; a duration alone does not imply a position.
    ULONGLONG processStarted = 0;
};

bool IsDomesticApp(std::string_view app);
bool SamePlayerApp(std::string_view a, std::string_view b);
// A playing source beats a paused one. Among equals prefer music, then the
// system's current session. A quiet caption alone cannot displace SMTC.
int PlayerPriority(std::string_view app, bool playing, bool current, bool windowOnly);
std::optional<DomesticPlayer> ParseDomesticTitle(std::string_view app, std::wstring_view caption);
bool StillCurrent(const DomesticPlayer& player);

// The history file is shared by all instances. Cache only a single, identified
// process and never promote a previous run's history on a silent startup.
class BodianHistory {
public:
    void Apply(std::vector<DomesticPlayer>& players, const std::wstring& database = {});
private:
    std::optional<DomesticPlayer> confirmed_;
};

struct DomesticPlayers {
    // The shared media worker owns the COM apartment and scan interval.
    // A SodaMusic main window with no song title is a candidate for UIA only.
    std::vector<DomesticPlayer> Scan();
private:
    BodianHistory bodian_;
};
}
