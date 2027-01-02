#include "platform/windows/widget_ui/vinyl_record.h"
#include "platform/windows/lume_resource.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace lume::platform::windows {
namespace {
constexpr float Pi = 3.14159265358979323846f;

// NetEase classic needle replica. The arm is one rigid sprite-like drawing
// around its pivot: pivot 1.40 R above the platter centre, reach 0.95 R. In
// its natural orientation the stylus lands on the outer groove in the upper
// right quadrant (~40 degrees clockwise from twelve o'clock, radius ~0.77 R);
// pausing swings the whole arm clockwise by 30 degrees clear of the record.
constexpr float NeedleUnitLength = 391.9f;
constexpr float NeedleForearm = 39.f * Pi / 180.f;
constexpr float NeedlePivotHeight = 1.40f;
constexpr float NeedleReach = .95f;
constexpr float NeedleParkedSwing = 30.f * Pi / 180.f;
float NeedleOverall() { return std::atan2(202.56f, 335.47f); }

struct RefPoint { float x, y; };
struct ArmTransform {
    float pivotX = 0, pivotY = 0;
    float cs = 1, sn = 0;
    float unit = 1;
    RefPoint Apply(float x, float y) const {
        return {pivotX + unit * (x * cs - y * sn), pivotY + unit * (x * sn + y * cs)};
    }
};
struct Tonearm {
    RefPoint pivot;
    float phi = 0, reach = 0;
};

constexpr std::array<RefPoint, 18> NeedleTube{{
    {2, 20}, {5, 38}, {6.2f, 44}, {9.5f, 60}, {12.7f, 76}, {15.8f, 92}, {19.0f, 108},
    {22.3f, 124}, {25.8f, 140}, {29.7f, 156}, {33.9f, 172}, {38.8f, 188}, {44.9f, 204},
    {56.1f, 220}, {73.0f, 236}, {92.1f, 252}, {112.3f, 268}, {128.0f, 281.2f},
}};

const std::vector<RefPoint>& NeedleTubePath() {
    static const std::vector<RefPoint> smooth = [] {
        std::vector<RefPoint> out;
        constexpr int steps = 5;
        out.reserve((NeedleTube.size() - 1) * steps + 1);
        for (std::size_t i = 0; i + 1 < NeedleTube.size(); ++i) {
            const auto p0 = NeedleTube[i > 0 ? i - 1 : 0];
            const auto p1 = NeedleTube[i];
            const auto p2 = NeedleTube[i + 1];
            const auto p3 = NeedleTube[i + 2 < NeedleTube.size() ? i + 2 : NeedleTube.size() - 1];
            for (int j = 0; j < steps; ++j) {
                const float t = static_cast<float>(j) / steps, t2 = t * t, t3 = t2 * t;
                out.push_back({
                    .5f * (2 * p1.x + (-p0.x + p2.x) * t +
                        (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 +
                        (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3),
                    .5f * (2 * p1.y + (-p0.y + p2.y) * t +
                        (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 +
                        (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3),
                });
            }
        }
        out.push_back(NeedleTube.back());
        return out;
    }();
    return smooth;
}

RefPoint NeedleForearmPoint(float s, float t) {
    const float ca = std::cos(NeedleForearm), sa = std::sin(NeedleForearm);
    return {94.5f + s * ca - t * sa, 256.0f + s * sa + t * ca};
}

void FillRoundedBlock(WidgetCanvas& c, const ArmTransform& tr, RefPoint center, float localU, float localV,
                      float length, float height, float radius, RefPoint shadow,
                      std::uint32_t rgb, float alpha) {
    const float hl = length * .5f, hh = height * .5f;
    const float rr = std::clamp(radius, 0.f, std::min(hl, hh));
    const float ca = std::cos(NeedleForearm), sa = std::sin(NeedleForearm);
    const float baseX = center.x + shadow.x, baseY = center.y + shadow.y;
    const auto emit = [&](std::vector<float>& points, float u, float v) {
        const float lu = u + localU, lv = v + localV;
        const auto p = tr.Apply(baseX + lu * ca - lv * sa, baseY + lu * sa + lv * ca);
        points.push_back(p.x); points.push_back(p.y);
    };
    struct Corner { float u, v, a0, a1; };
    const Corner corners[4] = {
        {hl - rr, -hh + rr, -Pi * .5f, 0},
        {hl - rr, hh - rr, 0, Pi * .5f},
        {-hl + rr, hh - rr, Pi * .5f, Pi},
        {-hl + rr, -hh + rr, Pi, Pi * 1.5f},
    };
    std::vector<float> points;
    points.reserve(4 * 6 * 2);
    constexpr int steps = 5;
    for (const auto& corner : corners) {
        for (int i = 0; i <= steps; ++i) {
            const float a = corner.a0 + (corner.a1 - corner.a0) * (static_cast<float>(i) / steps);
            emit(points, corner.u + std::cos(a) * rr, corner.v + std::sin(a) * rr);
        }
    }
    c.Polygon(points, rgb, alpha);
}

RefPoint ForearmBlockPoint(RefPoint center, float u, float v, RefPoint shadow = {}) {
    const float ca = std::cos(NeedleForearm), sa = std::sin(NeedleForearm);
    return {center.x + shadow.x + u * ca - v * sa, center.y + shadow.y + u * sa + v * ca};
}

void DrawTonearm(WidgetCanvas& c, const Tonearm& arm, float opacity) {
    const float theta = NeedleOverall() - arm.phi;
    const ArmTransform tr{arm.pivot.x, arm.pivot.y, std::cos(theta), std::sin(theta), arm.reach / NeedleUnitLength};
    const float unit = tr.unit;
    const auto head = NeedleForearmPoint(68.f, -3.2f);
    const auto tail = NeedleForearmPoint(114.f, -6.25f);
    const auto notchA = NeedleForearmPoint(31.f, -2.1f);
    const auto notchB = NeedleForearmPoint(38.4f, -2.1f);
    constexpr float ShX = 3.2f, ShY = 4.4f, ShA = .17f;
    const auto& tube = NeedleTubePath();

    const auto strokeTube = [&](float ox, float oy, std::uint32_t rgb, float alpha, float width) {
        std::vector<float> points;
        points.reserve(tube.size() * 2);
        for (const auto& p : tube) {
            const auto s = tr.Apply(p.x + ox, p.y + oy);
            points.push_back(s.x); points.push_back(s.y);
        }
        c.Polyline(points, rgb, alpha, width * unit);
    };
    const auto strokeTwo = [&](RefPoint a, RefPoint b, std::uint32_t rgb, float alpha, float width) {
        const auto sa = tr.Apply(a.x, a.y), sb = tr.Apply(b.x, b.y);
        c.Polyline({sa.x, sa.y, sb.x, sb.y}, rgb, alpha, width * unit);
    };

    /* 1. Soft cast shadow, offset in the arm's own frame. */
    strokeTube(ShX, ShY, 0x000000, ShA * opacity, 17.8f);
    const auto knobShadow = tr.Apply(ShX, ShY);
    const float knobShadowR = 38.f * unit;
    c.Ellipse({knobShadow.x - knobShadowR, knobShadow.y - knobShadowR,
        knobShadowR * 2, knobShadowR * 2}, 0x000000, ShA * opacity);
    FillRoundedBlock(c, tr, head, 0, 0, 56, 27.6f, 8.5f, {ShX, ShY}, 0x000000, ShA * opacity);
    FillRoundedBlock(c, tr, tail, 0, 0, 40, 38.7f, 10.5f, {ShX, ShY}, 0x000000, ShA * opacity);

    /* 2. Curved white tone-arm tube (bright edges, softly shaded core). */
    strokeTube(0, 0, 0xededed, opacity, 17.8f);
    strokeTube(0, 0, 0xb3b3b3, .62f * opacity, 11.5f);

    /* 3. Dark coupling slot just before the headshell. */
    strokeTwo(notchA, notchB, 0x1d1d1d, opacity, 6.0f);

    /* 4. Capsule headshell + two-slot stylus block. */
    FillRoundedBlock(c, tr, head, 0, 0, 56, 27.6f, 8.5f, {}, 0xececec, opacity);
    FillRoundedBlock(c, tr, head, 0, 3.5f, 45, 14, 6.5f, {}, 0xb7b7b7, .52f * opacity);
    FillRoundedBlock(c, tr, tail, 0, 0, 40, 38.7f, 10.5f, {}, 0xe7e7e7, opacity);
    FillRoundedBlock(c, tr, tail, 0, 1.5f, 31, 24, 9, {}, 0xb2b2b2, .50f * opacity);
    for (const float slotY : {-7.95f, 10.35f}) {
        strokeTwo(ForearmBlockPoint(tail, -13, slotY), ForearmBlockPoint(tail, 15, slotY),
            0x4c4c4c, .96f * opacity, 4.2f);
    }

    /* 5. Round gimbal knob (metallic vertical shading approximated with
     * concentric fills so the card needs no gradients or extra bitmaps). */
    const auto pivot = arm.pivot;
    const float knobR = 38.f * unit;
    c.Ellipse({pivot.x - knobR, pivot.y - knobR, knobR * 2, knobR * 2}, 0xb0b0b0, opacity);
    const auto knobLight = tr.Apply(0, 10.f);
    const float knobLightR = 27.f * unit;
    c.Ellipse({knobLight.x - knobLightR, knobLight.y - knobLightR,
        knobLightR * 2, knobLightR * 2}, 0xf2f2f2, .9f * opacity);
    const float hubR = 16.f * unit;
    c.Ellipse({pivot.x - hubR, pivot.y - hubR, hubR * 2, hubR * 2}, 0x7f7f7f, opacity);
    const auto hubLight = tr.Apply(0, 4.5f);
    const float hubLightR = 10.f * unit;
    c.Ellipse({hubLight.x - hubLightR, hubLight.y - hubLightR,
        hubLightR * 2, hubLightR * 2}, 0x9c9c9c, .72f * opacity);
    c.AnnularSector(pivot.x, pivot.y, 15.4f * unit, 16.6f * unit, 0, 360, 0xd2d2d2, .38f * opacity);
}

Tonearm VinylTonearm(WidgetRect disc, float phase, float jitterDeg) {
    const float r = disc.width * .5f;
    const float cx = disc.x + r, cy = disc.y + r;
    const RefPoint pivot{cx, cy - NeedlePivotHeight * r};
    const float reach = NeedleReach * r;
    const float grooveDir = NeedleOverall();
    const float restDir = grooveDir + NeedleParkedSwing;
    const float phi = restDir + (grooveDir - restDir) * phase + jitterDeg * Pi / 180.f;
    return {pivot, phi, reach};
}

float Smooth01(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
} // namespace

void DrawVinylRecord(WidgetCanvas& c, WidgetRect art, float k, const VinylRecord& record, float opacity) {
    if (opacity <= 0) return;
    const float cx=art.x+art.width/2,cy=art.y+art.height/2,r=art.width/2;
    // Keep the platter's opaque face aligned; the asset includes soft shadow padding.
    const float pad=art.width*24.f/464.f;
    if(!c.ImageResource(IDR_WIDGET_VINYL_PLATTER,
        {art.x-pad,art.y-pad,art.width+2*pad,art.height+2*pad},opacity))
        c.Ellipse(art,0x17191c,opacity);
    const float label=r*.43f;
    c.Ellipse({cx-label-2*k,cy-label-2*k,(label+2*k)*2,(label+2*k)*2},0x08090b,opacity);
    if(record.cover)c.RotatedImage(record.cover,{cx-label,cy-label,label*2,label*2},record.degrees,label,opacity);
    else {
        c.Ellipse({cx-label,cy-label,label*2,label*2},0x272d38,opacity);
        c.AnnularSector(cx,cy,label*.68f,label*.75f,record.degrees,220,0x8299b7,.55f*opacity);
        const float a=record.degrees*Pi/180.f;
        c.Ellipse({cx+std::sin(a)*label*.5f-2*k,cy-std::cos(a)*label*.5f-2*k,4*k,4*k},0xffffff,.5f*opacity);
    }
    c.Ellipse({cx-3*k,cy-3*k,6*k,6*k},0xe0e3e8,opacity);
    c.Ellipse({cx-k,cy-k,2*k,2*k},0x1a1c20,opacity);
    const float phase = record.loaded ? std::clamp(record.armPhase, 0.f, 1.f) : 0.f;
    const float jitter = record.loaded ? record.jitterDeg : 0.f;
    DrawTonearm(c, VinylTonearm(art, phase, jitter), opacity);
}

namespace {
// Record-player motion, matched to the previewed card: a slow ~20 s turn, the
// rigid tonearm swinging between parked and groove over 300 ms with ease-in-out,
// an inertial stop after pause, and a gentle 1.8 Hz sway once the needle rides
// the groove.
constexpr float SpinDegPerSecond = 18.f;
constexpr float SpinUpTau = .16f, SpinDownTau = .22f;
constexpr float SpinStopOmega = .04f;
constexpr float SwingSeconds = .30f;
constexpr float ArmSeatTau = .12f;
constexpr float SwayDeg = .5f, SwayHz = 1.8f;
float EaseInOutCubic(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t < .5f ? 4.f * t * t * t : 1.f - std::pow(2.f - 2.f * t, 3.f) * .5f;
}
} // namespace

void VinylAnimator::StartArm(float to, float seconds) {
    armAnim_ = true;
    armFrom_ = armPhase_; armTo_ = to;
    armTime_ = 0; armDuration_ = std::max(.001f, seconds);
}
void VinylAnimator::SetSeated(bool seated) {
    if (seated_ == seated) return;
    seated_ = seated;
    StartArm(seated ? 1.f : 0.f, SwingSeconds);
}
void VinylAnimator::Snap(bool seated) {
    seated_ = seated;
    armAnim_ = false;
    armPhase_ = seated ? 1.f : 0.f;
    armSeat_ = seated ? 1.f : 0.f;
    omega_ = 0; vibrating_ = false; clock_ = 0;
}
void VinylAnimator::ResetSpin() { degrees_ = 0; }
void VinylAnimator::Advance(float dtSeconds) {
    if (!(dtSeconds > 0.f)) return;
    vibrating_ = true;
    clock_ += dtSeconds;
    if (clock_ > 3600.f) clock_ = std::fmod(clock_, 3600.f);
    if (armAnim_) {
        armTime_ += dtSeconds;
        const float t = std::clamp(armTime_ / armDuration_, 0.f, 1.f);
        armPhase_ = armFrom_ + (armTo_ - armFrom_) * EaseInOutCubic(t);
        if (t >= 1.f) { armPhase_ = armTo_; armAnim_ = false; }
    }
    if (seated_) omega_ += (SpinDegPerSecond - omega_) * (1.f - std::exp(-dtSeconds / SpinUpTau));
    else {
        omega_ *= std::exp(-dtSeconds / SpinDownTau);
        if (omega_ < SpinStopOmega) omega_ = 0.f;
    }
    degrees_ = std::fmod(degrees_ + omega_ * dtSeconds, 360.f);
    // Groove sway fades in only once the arm has landed, matching the preview.
    const float seatTarget = (seated_ && !armAnim_) ? 1.f : 0.f;
    armSeat_ += (seatTarget - armSeat_) * (1.f - std::exp(-dtSeconds / ArmSeatTau));
    if (armSeat_ < .001f) armSeat_ = 0.f;
}
bool VinylAnimator::Animating() const {
    return seated_ || armAnim_ || omega_ > 0.f || armSeat_ > 0.f;
}
float VinylAnimator::JitterDeg() const {
    if (!vibrating_ || !seated_ || armSeat_ <= 0.f) return 0.f;
    // Dominant slow sway; two weaker incommensurate harmonics keep it organic.
    const float w = 2.f * Pi * SwayHz, t = clock_;
    const float s = .70f * std::sin(w * t) + .20f * std::sin(w * 1.62f * t + 1.3f) +
        .10f * std::sin(w * 2.41f * t + .4f);
    return SwayDeg * Smooth01(armSeat_) * s;
}
}
