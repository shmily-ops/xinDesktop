#pragma once
#include <functional>
#include <memory>
#include <vector>

namespace lume::platform::windows {
// System loopback analysis of whatever the default output device plays, so
// the spectrum follows any player. UI-thread-owned lifecycle; the worker only
// publishes magnitudes and a notification (post a message, touch no UI).
// Stop joins the worker.
class SpectrumCapture final {
public:
    explicit SpectrumCapture(std::function<void()> notify);
    ~SpectrumCapture();
    SpectrumCapture(const SpectrumCapture&)=delete;
    SpectrumCapture& operator=(const SpectrumCapture&)=delete;
    bool Start();
    // Pauses loopback/FFT while hidden; resume starts with fresh samples.
    void SetActive(bool active);
    // Number of bars currently drawn. Selects the analysis tier: <=8 bars
    // use a lightweight 5-band biquad meter, <=64 a 4096-point FFT and larger
    // row counts a 8192-point FFT.
    void SetDemand(std::size_t bars);
    void Stop();
    bool Running()const;
    struct Frame {
        // FFT magnitudes per channel (fine/medium tiers).
        std::vector<float> left,right;
        // Final stereo bar heights for the coarse 5-band tier.
        std::vector<float> levels;
        // RMS of the newest ~21 ms of raw time-domain samples (fine/medium
        // tiers); carries beat transients without the FFT window's latency.
        float envelope=0.f;
        unsigned sampleRate=0;
    };
    // Latest analysis frame; empty while nothing has been heard yet.
    Frame Latest()const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
