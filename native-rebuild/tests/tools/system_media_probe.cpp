#include "platform/windows/dynamic_island/system_media_session.h"
#include <windows.h>
#include <objbase.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <iomanip>
#include <iostream>
#include <thread>

namespace {
using lume::dynamic_island::Media;
using lume::platform::windows::SystemMediaSession;
using namespace winrt::Windows::Media::Control;
using namespace std::chrono_literals;
constexpr char Fixture[] = "Lume.Isolated.SeekFixture.1219";
constexpr wchar_t FixtureWide[] = L"Lume.Isolated.SeekFixture.1219";
constexpr wchar_t Artist[] = L"Private Lume SMTC Fixture";
constexpr std::wstring_view Prefix = L"Lume-Isolated-Seek-";

void Print(const std::optional<Media>& snapshot) {
    if (!snapshot || !snapshot->available) {
        std::cout << "available=0\n";
        return;
    }
    const auto& media = *snapshot;
    // Never log track names, artist strings, cover data, or installation paths.
    auto app = media.app.substr(media.app.find_last_of("/\\") + 1, 256);
    std::replace_if(app.begin(), app.end(), [](unsigned char c) { return c < 32; }, '?');
    std::cout << "available=1 app=" << app << " title=" << !media.title.empty()
              << " artist=" << !media.artist.empty() << " playing=" << media.playing
              << " known=" << media.positionKnown << " position=" << std::fixed << std::setprecision(3)
              << media.position << " duration=" << media.duration << " canSeek=" << media.canSeek
              << " percentage=" << media.percentage << " artwork=" << !media.artwork.empty() << std::endl;
}

bool FixtureTitle(std::wstring_view text) {
    if (text.substr(0, Prefix.size()) != Prefix || text.size() != Prefix.size() + 38 ||
        text[Prefix.size()] != L'{' || text.back() != L'}') return false;
    GUID id{};
    return SUCCEEDED(CLSIDFromString(std::wstring(text.substr(Prefix.size())).c_str(), &id)) && id != GUID{};
}

// Use the OS timeline for independent verification, not an extrapolated
// position or the boolean returned when the production worker queued the seek.
std::optional<double> ReadFixture(const GlobalSystemMediaTransportControlsSessionManager& manager,
                                  const std::wstring& title) {
    std::optional<double> position;
    for (const auto& session : manager.GetSessions()) {
        if (session.SourceAppUserModelId() != FixtureWide) continue;
        const auto metadata = session.TryGetMediaPropertiesAsync().get();
        if (!metadata || std::wstring_view(metadata.Title()) != title || metadata.Artist() != Artist) continue;
        if (position || !session.GetPlaybackInfo().Controls().IsPlaybackPositionEnabled()) return {};
        const auto timeline = session.GetTimelineProperties();
        if (timeline.StartTime() != 0s || timeline.EndTime() != 120s) return {};
        position = std::chrono::duration<double>(timeline.Position()).count();
    }
    return position;
}

int Seek(const std::wstring& title, double seconds) {
    const auto manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
    const auto window = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!window) return 8;
    struct Destroy { HWND h; ~Destroy() { DestroyWindow(h); } } destroy{window};
    SystemMediaSession session;
    constexpr UINT changed = WM_APP + 1;
    session.Watch(window, changed);
    const auto deadline = GetTickCount64() + 7500;
    std::optional<Media> sent;
    ULONGLONG enqueued = 0;
    unsigned notifications = 0;
    while (GetTickCount64() < deadline) {
        MSG message{};
        while (PeekMessageW(&message, window, changed, changed, PM_REMOVE)) ++notifications;
        const auto current = session.Snapshot();
        if (current && current->available) {
            const bool fixture = current->app == Fixture && current->title == title && current->artist == Artist;
            if (!fixture && sent) return 4;
            if (fixture && current->canSeek && current->positionKnown) {
                if (!sent) {
                    Print(current);
                    const auto before = ReadFixture(manager, title);
                    enqueued = GetTickCount64();
                    if (!notifications || !before || std::abs(*before - seconds) < 1 || current->duration != 120 ||
                        !session.Seek(current->session, current->id, seconds)) return 5;
                    const auto preview = session.Snapshot();
                    if (!preview || std::abs(preview->position - seconds) > .25) return 9;
                    std::cout << "preview_ms=" << GetTickCount64() - enqueued << '\n';
                    sent = current; // Exactly one dispatch, including when delivery is slow.
                } else if (current->session != sent->session || current->id != sent->id) return 6;
                else if (std::abs(current->position - seconds) <= 1.5) {
                    const auto actual = ReadFixture(manager, title);
                    if (actual && std::abs(*actual - seconds) < .01) {
                        Print(current);
                        std::cout << "SMTC_SEEK_PASS requested=" << seconds << " readback=" << *actual
                                  << " confirmed_ms=" << GetTickCount64() - enqueued
                                  << " notifications=" << notifications << '\n';
                        return 0;
                    }
                }
            }
        }
        std::this_thread::sleep_for(15ms);
    }
    std::cerr << (sent ? "SMTC seek was not confirmed\n" : "No matching seekable fixture; no request sent\n");
    return 7;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 1) {
            SystemMediaSession session;
            const auto start = std::chrono::steady_clock::now();
            for (int second = 1; second <= 8; ++second) {
                if (second == 1) session.Snapshot();
                std::this_thread::sleep_until(start + std::chrono::seconds(second));
                Print(session.Snapshot());
            }
            return 0;
        }
        if (argc != 4 || wcscmp(argv[1], L"--seek") || !FixtureTitle(argv[2])) return 2;
        wchar_t* end = nullptr;
        const double seconds = std::wcstod(argv[3], &end);
        if (end == argv[3] || *end || !std::isfinite(seconds) || seconds < 0 || seconds > 120) return 2;
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment { ~Apartment() { winrt::uninit_apartment(); } } apartment;
        return Seek(argv[2], seconds);
    } catch (...) {
        std::cerr << "Media session query failed\n";
        return 3;
    }
}
