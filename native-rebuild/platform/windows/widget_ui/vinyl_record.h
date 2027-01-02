#pragma once
#include "platform/windows/widget_ui/widget_canvas.h"

namespace lume::platform::windows {
struct VinylRecord {
    std::shared_ptr<const WidgetBitmap> cover;
    float progress=0, degrees=0;
    bool square=false, loaded=false, playing=false;
    float armPhase=0;   // 0 = parked beside the platter, 1 = needle seated in the groove
    float jitterDeg=0;  // instantaneous groove sway around the pivot (degrees)
};

// Motion for the record-player card, shared by the desktop widget and the
// island: spin-up / inertial spin-down, the rigid right-side reference tonearm
// swing (parked -> groove on play, groove -> parked on pause, 300 ms ease-in-out),
// and the slow sway of the needle riding the groove. Settled poses are
// deterministic, so static frames (hidden window, previews, system animations
// off) do not depend on draw timing.
class VinylAnimator {
public:
    // Desired seated state: true when a track is playing. A change starts the
    // rigid arm swing from the current arm phase.
    void SetSeated(bool seated);
    // Jump straight to the settled pose without animating (keeps the label angle).
    void Snap(bool seated);
    // Restart the label angle for a new track; keeps the current swing/spin.
    void ResetSpin();
    // Integrates by dtSeconds of wall time. Call only while a frame timer runs.
    void Advance(float dtSeconds);
    // True while the surface still needs timer ticks: seated playback (spin and
    // groove sway), an arm swing in flight, or a record still coasting down.
    bool Animating() const;
    bool Seated() const { return seated_; }
    float Degrees() const { return degrees_; }
    float ArmPhase() const { return armPhase_; }
    float JitterDeg() const;
private:
    void StartArm(float to, float seconds);
    bool seated_=false, armAnim_=false, vibrating_=false;
    float armPhase_=0, armFrom_=0, armTo_=0, armTime_=0, armDuration_=1;
    float armSeat_=0;   // 0 = sway suppressed, 1 = needle riding the groove
    float omega_=0, degrees_=0, clock_=0;
};

void DrawVinylRecord(WidgetCanvas&, WidgetRect platter, float designScale, const VinylRecord&, float opacity=1);
}
