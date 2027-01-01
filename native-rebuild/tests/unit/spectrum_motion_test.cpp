#include "core/spectrum/spectrum.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using lume::spectrum::Motion;

int main() {
    constexpr std::size_t bands = 72;
    std::vector<float> shown;

    // A paused loopback endpoint still delivers low-level noise. It must stay
    // silent instead of priming auto sensitivity until every bar is full.
    Motion noise;
    const std::vector<float> floorNoise(bands, .0005f);
    for (int frame = 0; frame < 600; ++frame) noise.Step(shown, floorNoise, 1.f / 60.f);
    float peak = 0.f;
    for (float value : shown) peak = std::max(peak, value);
    if (peak > .02f) return 1;

    // Music after a long quiet period must move without pinning every bar at
    // full height while the gain recovers.
    Motion music;
    std::vector<float> track(bands);
    for (int frame = 0; frame < 180; ++frame) {
        for (std::size_t i = 0; i < bands; ++i) {
            const float phase = static_cast<float>(frame) * .15f + static_cast<float>(i) * .37f;
            track[i] = .06f + .34f * std::fabs(std::sin(phase)) * (1.f - .004f * static_cast<float>(i));
        }
        music.Step(shown, track, 1.f / 60.f);
    }
    bool saturated = true;
    for (float value : shown) {
        if (value < .99f) saturated = false;
    }
    if (saturated) return 2;

    // Quiet, normal-volume music still has to use the full bar height range;
    // the old auto gain should not be capped at a small fixed multiplier.
    Motion quietMusic;
    for (int frame = 0; frame < 300; ++frame) {
        for (std::size_t i = 0; i < bands; ++i) {
            const float phase = static_cast<float>(frame) * .15f + static_cast<float>(i) * .37f;
            track[i] = .01f * (0.25f + 0.75f * std::fabs(std::sin(phase))) * (1.f - .004f * static_cast<float>(i));
        }
        quietMusic.Step(shown, track, 1.f / 60.f);
    }
    peak = 0.f;
    for (float value : shown) peak = std::max(peak, value);
    if (peak < .7f) return 4;

    // A quiet intro must become visible immediately instead of being treated
    // as silence until the old auto gain has crept up.
    Motion intro;
    float firstPeak = 0.f;
    peak = 0.f;
    for (int frame = 0; frame < 12; ++frame) {
        for (std::size_t i = 0; i < bands; ++i) {
            const float phase = static_cast<float>(frame) * .15f + static_cast<float>(i) * .37f;
            track[i] = .0012f * (0.25f + 0.75f * std::fabs(std::sin(phase))) * (1.f - .004f * static_cast<float>(i));
        }
        intro.Step(shown, track, 1.f / 60.f);
        if (frame == 0) {
            for (float value : shown) firstPeak = std::max(firstPeak, value);
        }
        for (float value : shown) peak = std::max(peak, value);
    }
    if (firstPeak < .2f || peak < .8f) return 5;

    // A sustained quiet passage after loud music must recover within about a
    // second, not stay suppressed for tens of seconds.
    Motion loudToQuiet;
    for (int frame = 0; frame < 120; ++frame) {
        for (std::size_t i = 0; i < bands; ++i) {
            const float phase = static_cast<float>(frame) * .15f + static_cast<float>(i) * .37f;
            track[i] = .4f * (0.25f + 0.75f * std::fabs(std::sin(phase))) * (1.f - .004f * static_cast<float>(i));
        }
        loudToQuiet.Step(shown, track, 1.f / 60.f);
    }
    for (int frame = 0; frame < 60; ++frame) {
        for (std::size_t i = 0; i < bands; ++i) {
            const float phase = static_cast<float>(frame) * .15f + static_cast<float>(i) * .37f;
            track[i] = .01f * (0.25f + 0.75f * std::fabs(std::sin(phase))) * (1.f - .004f * static_cast<float>(i));
        }
        loudToQuiet.Step(shown, track, 1.f / 60.f);
    }
    peak = 0.f;
    for (float value : shown) peak = std::max(peak, value);
    if (peak < .7f) return 6;

    // Short gaps between sparse quiet notes must not reset the reference and
    // make the next note disappear.
    Motion sparse;
    peak = 0.f;
    for (int note = 0; note < 3; ++note) {
        for (int frame = 0; frame < 12; ++frame) {
            for (std::size_t i = 0; i < bands; ++i) {
                const float phase = static_cast<float>(note * 22 + frame) * .15f + static_cast<float>(i) * .37f;
                track[i] = .0012f * (0.25f + 0.75f * std::fabs(std::sin(phase))) * (1.f - .004f * static_cast<float>(i));
            }
            sparse.Step(shown, track, 1.f / 60.f);
            if (note == 2) {
                for (float value : shown) peak = std::max(peak, value);
            }
        }
        std::fill(track.begin(), track.end(), 0.f);
        for (int frame = 0; frame < 10; ++frame) sparse.Step(shown, track, 1.f / 60.f);
    }
    if (peak < .7f) return 7;

    // Stopping playback must fall back to the hairline.
    std::fill(track.begin(), track.end(), 0.f);
    for (int frame = 0; frame < 120; ++frame) music.Step(shown, track, 1.f / 60.f);
    peak = 0.f;
    for (float value : shown) peak = std::max(peak, value);
    if (peak > .02f) return 3;

    std::printf("spectrum-motion: ok\n");
    return 0;
}
