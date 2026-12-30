#include "core/wallpaper/visibility_policy.h"
#include "core/application_settings/application_settings.h"
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
struct Rect { int left, top, right, bottom; };
struct Window { Rect bounds; bool desktop=false, shellOverlay=false; };
using Windows = std::vector<Window>;
using namespace lume::wallpaper;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

bool Reference(const Rect& screen, const Windows& windows) {
    for (int y = screen.top; y < screen.bottom; ++y) {
        for (int x = screen.left; x < screen.right; ++x) {
            bool covered = false;
            for (const auto& w : windows) {
                if (w.shellOverlay) continue;
                if (w.desktop) break;
                if (x >= w.bounds.left && x < w.bounds.right && y >= w.bounds.top && y < w.bounds.bottom) {
                    covered = true;
                    break;
                }
            }
            if (!covered) return false;
        }
    }
    return true;
}

void Verify() {
    const Rect left{-1920,0,0,1080}, right{0,0,1920,1080};
    Check(FullyCovered(left, Windows{{left}}, false), "full-screen game");
    Check(!FullyCovered(right, Windows{{{-1928,-8,8,1088}}}, false), "border on adjacent monitor");
    Check(!FullyCovered(right, Windows{{{0,0,1919,1080}}}, false), "one visible pixel column");
    Check(!FullyCovered(right, Windows{{{0,0,959,1080}},{{960,0,1920,1080}}}, false), "gap between windows");
    Check(FullyCovered(right, Windows{{{0,0,961,1080}},{{960,0,1920,1080}}}, false), "overlapping windows");
    Check(!FullyCovered(left, Windows{{left,false,true},{left,true},{left}}, false), "overlay and desktop");
    Check(!FullyCovered(left, Windows{{left}}, true), "show desktop");
    Check(!FullyCovered(right, Windows{}, false), "empty desktop");
    Check(lume::application_settings::Preferences{}.performanceSettings.restartAfterLockScreen, "resume default");
    Check(!PauseAfterUnlock(true,true,true) && PauseAfterUnlock(false,true,false), "unlock preference");
    Check(PauseAfterUnlock(true,false,true), "display notification cannot override lock policy");
    Check(PlaybackPaused(true,false) && PlaybackPaused(false,true) && !PlaybackPaused(false,false), "manual pause wins");
    Check(PollDelayMs(false,false,500)==2000 && PollDelayMs(true,false,500)==10000 &&
          PollDelayMs(true,true,500)==500, "event-driven heartbeat and desktop retry");
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> xy(-14,14);
    const Rect screen{-6,-5,6,5};
    for (int trial=0; trial<10000; ++trial) {
        Windows windows;
        for (int j=0; j<trial%20; ++j) {
            int x=xy(rng), y=xy(rng), x2=xy(rng), y2=xy(rng);
            if (x2<x) std::swap(x,x2);
            if (y2<y) std::swap(y,y2);
            windows.push_back({{x,y,x2,y2},false,rng()%7==0});
        }
        Check(FullyCovered(screen,windows,false)==Reference(screen,windows), "coverage differs from pixel reference");
    }
}
}
int main() {
    try { Verify(); }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << "Wallpaper policy and 10000 pixel-reference cases passed\n";
}
