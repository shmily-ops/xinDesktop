#include "platform/windows/widget_ui/vinyl_record.h"
#include "platform/windows/lume_resource.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace lume::platform::windows {
namespace {
constexpr float Pi = 3.14159265358979323846f;
constexpr float GrooveTrailRadius = 78.f;
constexpr unsigned GrooveTrailPixels = 192;

// The platter reflection stays fixed. The animated label and the needle's
// short streak are drawn separately over it.
std::shared_ptr<const WidgetBitmap> GrooveTrail() {
    static thread_local std::weak_ptr<const WidgetBitmap> cached;
    if (auto image = cached.lock()) return image;
    auto image = std::make_shared<WidgetBitmap>();
    image->width = image->height = GrooveTrailPixels;
    image->pixels.resize(GrooveTrailPixels * GrooveTrailPixels);
    const auto gaussian = [](float t) { return std::exp(-.5f * t * t); };
    const auto byte = [](float unit) { return static_cast<std::uint32_t>(std::lround(unit * 255)); };
    for (unsigned y = 0; y < GrooveTrailPixels; ++y) for (unsigned x = 0; x < GrooveTrailPixels; ++x) {
        const float dx = x + .5f - GrooveTrailPixels / 2.f, dy = y + .5f - GrooveTrailPixels / 2.f;
        const float radial = std::hypot(dx, dy) - GrooveTrailRadius;
        if (std::abs(radial) > 13.f) continue;
        float angle = std::atan2(dx, -dy) * 180.f / Pi;
        if (angle < -10.f) angle += 360.f;
        if (angle >= 118.f) continue;
        const float tail = angle < 0.f ? gaussian(angle / 2.5f) : std::pow(1.f - angle / 118.f, 1.8f);
        const float head = gaussian(angle / 11.f);
        const float core = tail * .7f * gaussian(radial / (.9f + head * .65f));
        const float halo = tail * (.14f + head * .15f) * gaussian(radial / (2.7f + head * 1.6f));
        const float under = halo * (1.f - core);
        image->pixels[y * GrooveTrailPixels + x] = (byte(core + under) << 24) |
            (byte(core * (.23f + .3f * head) + under * .05f) << 16) |
            (byte(core * (.67f + .19f * head) + under * .33f) << 8) |
            byte(core + under);
    }
    cached = image;
    return image;
}

struct VinylPoint { float x, y; };
VinylPoint Mix(VinylPoint a, VinylPoint b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}
struct Tonearm {
    VinylPoint pivot, tip;
    float grooveRadius = 0, angle = 0;
};
float Smooth01(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
// The arm is a rigid lever around its pivot: it swings between the parked tip
// (just outside the platter, lower right) and the groove tip solved from the
// two-circle intersection. phase blends the pivot-relative angle, jitterDeg
// adds the groove sway, so the arm, the blue needle tip and the groove streak
// all move together.
Tonearm VinylTonearm(WidgetRect disc, bool square, float phase, float jitterDeg, float progress) {
    const float r = disc.width / 2;
    const float cx = disc.x + r, cy = disc.y + r;
    const float px = (square ? .89f : .97f) * r, py = -(square ? 1.14f : .98f) * r;
    const VinylPoint pivot{cx + px, cy + py};
    const float reach = (square ? 1.85f : 1.68f) * r;
    const VinylPoint restTip{disc.x + disc.width + .07f * r, cy + .24f * r};
    const float grooveRadius = r * (.86f - .24f * progress);
    const float pivotDistance = std::hypot(px, py);
    const float theta = std::atan2(px, -py) + std::acos(std::clamp(
        (pivotDistance * pivotDistance + grooveRadius * grooveRadius - reach * reach) /
        (2.f * pivotDistance * grooveRadius), -1.f, 1.f));
    const VinylPoint grooveTip{cx + std::sin(theta) * grooveRadius, cy - std::cos(theta) * grooveRadius};
    const float restDir = std::atan2(restTip.x - pivot.x, restTip.y - pivot.y);
    const float grooveDir = std::atan2(grooveTip.x - pivot.x, grooveTip.y - pivot.y);
    const float phi = restDir + (grooveDir - restDir) * phase + jitterDeg * Pi / 180.f;
    Tonearm arm{pivot, {pivot.x + std::sin(phi) * reach, pivot.y + std::cos(phi) * reach}};
    arm.grooveRadius = std::hypot(arm.tip.x - cx, arm.tip.y - cy);
    arm.angle = std::atan2(arm.tip.x - cx, -(arm.tip.y - cy)) * 180.f / Pi;
    return arm;
}

void DrawTonearm(WidgetCanvas& c, const Tonearm& arm, float k, bool lit, float opacity) {
    const auto pivot = arm.pivot, tip = arm.tip;
    const VinylPoint a{pivot.x, pivot.y + 3.7f * k};
    const VinylPoint b{pivot.x - 2.f * k, a.y + (tip.y - a.y) * .6f};
    const VinylPoint d{tip.x + (pivot.x - tip.x) * .22f + 2.f * k, tip.y - 14.f * k};
    const auto shaft = [&](float t) {
        return Mix(Mix(Mix(a, b, t), Mix(b, d, t), t), Mix(Mix(b, d, t), Mix(d, tip, t), t), t);
    };
    std::array<VinylPoint, 16> spine{};
    for (std::size_t i = 0; i < spine.size(); ++i) spine[i] = shaft(static_cast<float>(i) / (spine.size() - 1));
    const auto stroke = [&](float x, float y, std::uint32_t color, float alpha, float width) {
        for (std::size_t i = 1; i < spine.size(); ++i)
            c.Line(spine[i - 1].x + x * k, spine[i - 1].y + y * k,
                spine[i].x + x * k, spine[i].y + y * k, color, alpha * opacity, width * k);
    };
    stroke(.9f, 1.25f, 0x000000, .15f, 3.8f);
    stroke(0, 0, 0x22262b, 1, 3.0f);
    stroke(-.24f, 0, 0x829099, 1, 2.0f);
    stroke(-.57f, -.1f, 0xe1e7e9, .84f, .75f);
    c.Ellipse({pivot.x - 7.2f*k, pivot.y - 6.1f*k, 15.4f*k, 15.4f*k}, 0x000000, .24f * opacity);
    c.Ellipse({pivot.x - 7.f*k, pivot.y - 7.f*k, 14.f*k, 14.f*k}, 0x20252a, opacity);
    c.AnnularSector(pivot.x, pivot.y, 5.5f*k, 6.8f*k, 220, 152, 0xb7c0c3, .47f * opacity);
    c.Ellipse({pivot.x - 4.f*k, pivot.y - 4.f*k, 8.f*k, 8.f*k}, 0x91999d, opacity);
    c.Ellipse({pivot.x - 2.5f*k, pivot.y - 3.f*k, 4.8f*k, 4.8f*k}, 0xd4d9db, .78f * opacity);
    const float length = std::hypot(tip.x - d.x, tip.y - d.y);
    const float ux = (tip.x - d.x) / length * k, uy = (tip.y - d.y) / length * k;
    const auto cap = [&](float start, float end, float offset, std::uint32_t color, float alpha, float width) {
        c.Line(tip.x - start * ux + offset * uy, tip.y - start * uy - offset * ux,
            tip.x - end * ux + offset * uy, tip.y - end * uy - offset * ux, color, alpha * opacity, width * k);
    };
    cap(8.4f, .1f, 0, 0x20272c, 1, 5.1f);
    cap(8.f, 1.4f, 0, 0x859198, 1, 4.0f);
    cap(7.7f, 1.45f, -.95f, 0xf0f4f5, .9f, 1.05f);
    cap(1.4f, 0, 0, lit ? 0x66cbff : 0xabb9bf, 1, 2.9f);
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
    const auto arm = VinylTonearm(art, record.square, phase, record.loaded ? record.jitterDeg : 0.f,
        std::clamp(record.progress, 0.f, 1.f));
    const bool lit = record.loaded && record.playing && phase > .62f;
    if (lit) {
        const float glow = Smooth01((phase - .55f) / .45f);
        if (glow > .004f) {
            const float half = arm.grooveRadius * GrooveTrailPixels / (2 * GrooveTrailRadius);
            c.RotatedImage(GrooveTrail(), {cx - half, cy - half, 2 * half, 2 * half}, arm.angle, 0, opacity * glow);
        }
    }
    DrawTonearm(c, arm, k, lit, opacity);
}

namespace {
// Record-player motion, matched to the previewed card: a slow 20 s turn, the
// needle dropping over ~0.5 s and lifting over ~0.3 s, an inertial stop after
// pause, and a gentle 1.8 Hz sway of the arm while the needle rides the groove.
constexpr float SpinDegPerSecond = 18.f;
constexpr float SpinUpTau = .16f, SpinDownTau = .22f;
constexpr float SpinStopOmega = .04f;
constexpr float DropSeconds = .52f, LiftSeconds = .32f;
constexpr float SwayDeg = .5f, SwayHz = 1.8f;
float EaseInOutCubic(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t < .5f ? 4.f * t * t * t : 1.f - std::pow(2.f - 2.f * t, 3.f) * .5f;
}
float EaseOutBack(float t) {
    constexpr float s = 1.2f, c = s + 1.f;
    t = std::clamp(t, 0.f, 1.f);
    const float u = t - 1.f;
    return 1.f + c * u * u * u + s * u * u;
}
} // namespace

void VinylAnimator::StartArm(float to, float seconds, bool drop) {
    armAnim_ = true; armDropping_ = drop;
    armFrom_ = armPhase_; armTo_ = to;
    armTime_ = 0; armDuration_ = std::max(.001f, seconds);
}
void VinylAnimator::SetSeated(bool seated) {
    if (seated_ == seated) return;
    seated_ = seated;
    if (seated) StartArm(1.f, DropSeconds, true);
    else StartArm(0.f, LiftSeconds, false);
}
void VinylAnimator::Snap(bool seated) {
    seated_ = seated;
    armAnim_ = false;
    armPhase_ = seated ? 1.f : 0.f;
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
        const float eased = armDropping_ ? EaseOutBack(t) : EaseInOutCubic(t);
        armPhase_ = armFrom_ + (armTo_ - armFrom_) * eased;
        if (t >= 1.f) { armPhase_ = armTo_; armAnim_ = false; }
    }
    if (seated_) omega_ += (SpinDegPerSecond - omega_) * (1.f - std::exp(-dtSeconds / SpinUpTau));
    else {
        omega_ *= std::exp(-dtSeconds / SpinDownTau);
        if (omega_ < SpinStopOmega) omega_ = 0.f;
    }
    degrees_ = std::fmod(degrees_ + omega_ * dtSeconds, 360.f);
}
bool VinylAnimator::Animating() const { return seated_ || armAnim_ || omega_ > 0.f; }
float VinylAnimator::JitterDeg() const {
    if (!vibrating_ || armPhase_ <= .9f) return 0.f;
    // Dominant slow sway; two weaker incommensurate harmonics keep it organic.
    const float w = 2.f * Pi * SwayHz, t = clock_;
    const float s = .70f * std::sin(w * t) + .20f * std::sin(w * 1.62f * t + 1.3f) +
        .10f * std::sin(w * 2.41f * t + .4f);
    return SwayDeg * Smooth01((armPhase_ - .9f) / .1f) * s;
}
}
