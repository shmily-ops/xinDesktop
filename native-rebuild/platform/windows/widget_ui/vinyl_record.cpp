#include "platform/windows/widget_ui/vinyl_record.h"
#include "platform/windows/lume_resource.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace lume::platform::windows {
namespace {
constexpr float Pi = 3.14159265358979323846f;

// Right-side overhead tonearm traced 1:1 from the approved reference image.
// All geometry below is in reference-image pixels: the platter outer radius is
// 112 around (126, 131), the round mounting pivot sits at (252.5, 36), and the
// stylus lands at (182, 206) on the lower-right grooves. The arm is rigid: every
// pose rotates this exact drawing around the inner pivot ball.
constexpr float RefArmRadius = 112.f;
constexpr float RefCenterX = 126.f, RefCenterY = 131.f;
constexpr float RefPivotX = 252.5f, RefPivotY = 36.f;
constexpr float RefHaloX = 254.f, RefHaloY = 35.6f, RefHaloRadius = 12.4f;
constexpr float RefContactX = 182.f, RefContactY = 206.f;
constexpr float RefRestPhi = -.09f;

float RefArmReach() { return std::hypot(RefPivotX - RefContactX, RefPivotY - RefContactY); }
float RefArmPlayPhi() { return std::atan2(RefPivotX - RefContactX, RefContactY - RefPivotY); }

struct RefPoint { float x = 0, y = 0; };
struct RefShape {
    float x = 0, y = 0, angle = 0, len = 0, thick = 0, radius = 0;
};
struct ArmTransform {
    float pivotX = 0, pivotY = 0;
    float cs = 1, sn = 0;
    float unit = 1;
    RefPoint Apply(float x, float y) const {
        const float lx = x - RefPivotX, ly = y - RefPivotY;
        return {pivotX + unit * (lx * cs - ly * sn), pivotY + unit * (lx * sn + ly * cs)};
    }
};
struct Tonearm {
    RefPoint pivot;
    float phi = 0, reach = 0;
};

constexpr RefShape RefCapsule{168.3f, 193.4f, -32.f * Pi / 180.f, 31.f, 14.5f, 7.25f};
constexpr RefShape RefStylus{178.6f, 201.4f, 56.f * Pi / 180.f, 10.4f, 4.2f, 1.9f};

const std::vector<RefPoint>& RefTubePath() {
    static constexpr RefPoint tube[] = {
        {249.0f, 44.0f}, {246.4f, 52.0f}, {243.6f, 60.0f}, {240.8f, 68.0f},
        {238.0f, 76.0f}, {235.0f, 84.0f}, {231.8f, 90.0f}, {227.6f, 100.0f},
        {222.8f, 110.0f}, {219.7f, 120.0f}, {216.6f, 130.0f}, {214.4f, 140.0f},
        {211.5f, 150.0f}, {208.5f, 160.0f}, {205.2f, 167.0f}, {201.6f, 171.5f},
        {197.2f, 175.5f}, {192.3f, 179.0f}, {187.5f, 182.0f}, {183.8f, 184.5f},
    };
    static const std::vector<RefPoint> smooth = [] {
        std::vector<RefPoint> out;
        constexpr int steps = 10;
        const std::size_t count = sizeof(tube) / sizeof(tube[0]);
        out.reserve((count - 1) * steps + 1);
        for (std::size_t i = 0; i + 1 < count; ++i) {
            const auto p0 = tube[i > 0 ? i - 1 : 0];
            const auto p1 = tube[i];
            const auto p2 = tube[i + 1];
            const auto p3 = tube[i + 2 < count ? i + 2 : count - 1];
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
        out.push_back(tube[count - 1]);
        return out;
    }();
    return smooth;
}

RefPoint ShapePoint(const RefShape& shape, float lx, float ly) {
    const float ca = std::cos(shape.angle), sa = std::sin(shape.angle);
    return {shape.x + lx * ca - ly * sa, shape.y + lx * sa + ly * ca};
}

std::vector<float> RoundedShape(const ArmTransform& tr, const RefShape& shape,
                                float grow = 0, float dx = 0, float dy = 0) {
    const float halfLen = (shape.len + grow * 2) * .5f;
    const float halfThick = (shape.thick + grow * 2) * .5f;
    const float rr = std::clamp(shape.radius + grow, .1f, std::min(halfLen, halfThick));
    const float ca = std::cos(shape.angle), sa = std::sin(shape.angle);
    struct Corner { float u, v, a0, a1; };
    const Corner corners[4] = {
        {halfLen - rr, -halfThick + rr, -Pi * .5f, 0},
        {halfLen - rr, halfThick - rr, 0, Pi * .5f},
        {-halfLen + rr, halfThick - rr, Pi * .5f, Pi},
        {-halfLen + rr, -halfThick + rr, Pi, Pi * 1.5f},
    };
    std::vector<float> points;
    points.reserve(4 * 7 * 2);
    constexpr int steps = 6;
    for (const auto& corner : corners) {
        for (int i = 0; i <= steps; ++i) {
            const float a = corner.a0 + (corner.a1 - corner.a0) * (static_cast<float>(i) / steps);
            const float lu = corner.u + std::cos(a) * rr;
            const float lv = corner.v + std::sin(a) * rr;
            const RefPoint p = tr.Apply(shape.x + dx + lu * ca - lv * sa,
                                        shape.y + dy + lu * sa + lv * ca);
            points.push_back(p.x);
            points.push_back(p.y);
        }
    }
    return points;
}

std::vector<float> Closed(const std::vector<float>& points) {
    if (points.size() < 2) return points;
    std::vector<float> out = points;
    out.push_back(points[0]);
    out.push_back(points[1]);
    return out;
}

void DrawShape(WidgetCanvas& c, const ArmTransform& tr, const RefShape& shape,
               std::uint32_t fill, float alpha, float opacity, float dx = 0, float dy = 0) {
    c.Polygon(RoundedShape(tr, shape, 0, dx, dy), fill, alpha * opacity);
}

void StrokeShape(WidgetCanvas& c, const ArmTransform& tr, const RefShape& shape,
                 std::uint32_t rgb, float alpha, float width, float opacity) {
    c.Polyline(Closed(RoundedShape(tr, shape)), rgb, alpha * opacity, width * tr.unit);
}

void DrawTonearm(WidgetCanvas& c, const Tonearm& arm, float opacity) {
    const float delta = arm.phi - RefArmPlayPhi();
    const ArmTransform tr{arm.pivot.x, arm.pivot.y, std::cos(delta), std::sin(delta),
        arm.reach / RefArmReach()};
    const float unit = tr.unit;
    const auto& tube = RefTubePath();

    const auto strokeTube = [&](float ox, float oy, std::uint32_t rgb, float alpha, float width) {
        std::vector<float> points;
        points.reserve(tube.size() * 2);
        for (const auto& p : tube) {
            const auto s = tr.Apply(p.x + ox, p.y + oy);
            points.push_back(s.x); points.push_back(s.y);
        }
        c.Polyline(points, rgb, alpha * opacity, width * unit);
    };
    const auto haloCenter = [&](float ox, float oy) { return tr.Apply(RefHaloX + ox, RefHaloY + oy); };
    const auto ball = [&](float ox, float oy) { return tr.Apply(RefPivotX + ox, RefPivotY + oy); };

    /* 1. Soft multi-pass cast shadow on the vinyl / glass. */
    const auto shadowPass = [&](float dx, float dy, float grow, float alpha) {
        strokeTube(dx, dy, 0x000000, alpha, 4.4f + grow);
        const RefShape capShadow{RefCapsule.x, RefCapsule.y, RefCapsule.angle,
            RefCapsule.len + grow * 1.1f, RefCapsule.thick + grow * 1.1f, RefCapsule.radius + grow * .55f};
        const RefShape stylusShadow{RefStylus.x, RefStylus.y, RefStylus.angle,
            RefStylus.len + grow * .9f, RefStylus.thick + grow * .9f, RefStylus.radius + grow * .45f};
        DrawShape(c, tr, capShadow, 0x000000, alpha, opacity, dx, dy);
        DrawShape(c, tr, stylusShadow, 0x000000, alpha, opacity, dx, dy);
        const auto shadowHalo = haloCenter(dx, dy);
        const float hr = (RefHaloRadius + grow * .35f) * unit;
        c.Ellipse({shadowHalo.x - hr, shadowHalo.y - hr, hr * 2, hr * 2}, 0x000000, alpha * opacity);
    };
    // The soft shadow is built from three overlapping passes; each grows the
    // tube, capsule, stylus and pivot halo by a different amount.
    shadowPass(1.2f, 1.7f, 2.6f, .075f);
    shadowPass(1.9f, 2.6f, 1.3f, .085f);
    shadowPass(2.2f, 3.0f, .4f, .085f);

    /* 2. Translucent round base halo (pivot mount). */
    const auto hc = haloCenter(0, 0);
    const float haloR = RefHaloRadius * unit;
    c.Ellipse({hc.x - haloR, hc.y - haloR, haloR * 2, haloR * 2}, 0xf2f6fb, .74f * opacity);
    const auto hi = haloCenter(-2.6f, -2.4f);
    const float hiR = haloR * .68f;
    c.Ellipse({hi.x - hiR, hi.y - hiR, hiR * 2, hiR * 2}, 0xffffff, .62f * opacity);
    const float hi2 = haloR * .28f;
    c.Ellipse({hi.x - hi2, hi.y - hi2, hi2 * 2, hi2 * 2}, 0xffffff, .85f * opacity);
    c.AnnularSector(hc.x, hc.y, std::max(0.f, haloR - .45f * unit), haloR + .45f * unit,
        0, 360, 0xa0a9b8, .34f * opacity);
    const float innerR = std::max(0.f, haloR - 1.7f * unit);
    c.AnnularSector(hc.x, hc.y, std::max(0.f, innerR - .425f * unit), innerR + .425f * unit,
        0, 360, 0xffffff, .62f * opacity);

    /* 3. Short rear handle (rigid with the arm). */
    constexpr float HandleAngle = -56.f * Pi / 180.f;
    const RefPoint handleCenter = ShapePoint({RefPivotX, RefPivotY, HandleAngle, 0.f, 0.f, 0.f}, 10.f, 0.f);
    const RefShape handle{handleCenter.x, handleCenter.y, HandleAngle, 19.f, 4.2f, 2.1f};
    DrawShape(c, tr, handle, 0xf6f7f9, 1.f, opacity);
    StrokeShape(c, tr, handle, 0x767e8c, .55f, .8f, opacity);

    /* 4. Long gently-curved white tone arm tube. */
    strokeTube(0, 0, 0x626a78, .50f, 4.9f);
    strokeTube(0, 0, 0xf3f4f6, 1.f, 4.0f);
    strokeTube(0, 0, 0xffffff, .96f, 1.9f);

    /* 5. Stylus block (tucked under the capsule). */
    DrawShape(c, tr, RefStylus, 0xf3f4f6, 1.f, opacity);
    StrokeShape(c, tr, RefStylus, 0x626a78, .55f, .75f, opacity);

    /* 6. Capsule headshell. */
    DrawShape(c, tr, RefCapsule, 0xdde0e7, 1.f, opacity);
    const RefShape capTop{RefCapsule.x, RefCapsule.y, RefCapsule.angle, 29.5f, 10.5f, 5.25f};
    DrawShape(c, tr, capTop, 0xf8f9fb, 1.f, opacity);
    const RefPoint capTopShift = ShapePoint({RefCapsule.x, RefCapsule.y, RefCapsule.angle, 0.f, 0.f, 0.f}, 0.f, -2.0f);
    const RefShape capTopShifted{capTopShift.x, capTopShift.y, RefCapsule.angle, 28.5f, 7.6f, 3.8f};
    DrawShape(c, tr, capTopShifted, 0xffffff, .85f, opacity);
    const RefPoint bandCenter = ShapePoint({RefCapsule.x, RefCapsule.y, RefCapsule.angle, 0.f, 0.f, 0.f}, 0.f, -4.1f);
    const RefShape highlight{bandCenter.x, bandCenter.y, RefCapsule.angle, 21.f, 3.f, 1.5f};
    DrawShape(c, tr, highlight, 0xffffff, .82f, opacity);
    const RefPoint notchCenter = ShapePoint({RefCapsule.x, RefCapsule.y, RefCapsule.angle, 0.f, 0.f, 0.f}, 13.75f, 2.6f);
    const RefShape notch{notchCenter.x, notchCenter.y, RefCapsule.angle, 2.1f, 7.2f, 1.f};
    DrawShape(c, tr, notch, 0x383e4a, .82f, opacity);
    StrokeShape(c, tr, RefCapsule, 0x60686e, .58f, .85f, opacity);

    /* 7. Inner round pivot ball on top. */
    const auto ballCenter = ball(0, 0);
    const float ballR = 6.45f * unit;
    c.Ellipse({ballCenter.x - ballR, ballCenter.y - ballR, ballR * 2, ballR * 2}, 0xc3c8d2, opacity);
    const auto outerLight = ball(-.8f, -.8f);
    const float outerLightR = ballR * .86f;
    c.Ellipse({outerLight.x - outerLightR, outerLight.y - outerLightR,
        outerLightR * 2, outerLightR * 2}, 0xf4f5f7, .96f * opacity);
    const auto coreLight = ball(-1.3f, -1.4f);
    const float coreLightR = ballR * .55f;
    c.Ellipse({coreLight.x - coreLightR, coreLight.y - coreLightR,
        coreLightR * 2, coreLightR * 2}, 0xffffff, .95f * opacity);
    c.AnnularSector(ballCenter.x, ballCenter.y, std::max(0.f, ballR - .425f * unit),
        ballR + .425f * unit, 0, 360, 0x747c8a, .58f * opacity);
    std::vector<float> arcPoints;
    constexpr int arcSteps = 12;
    const float a0 = Pi * .78f, a1 = Pi * 1.68f;
    for (int i = 0; i <= arcSteps; ++i) {
        const float a = a0 + (a1 - a0) * (static_cast<float>(i) / arcSteps);
        const auto q = tr.Apply(RefPivotX - 1.9f + std::cos(a) * 2.f,
                                RefPivotY - 2.2f + std::sin(a) * 2.f);
        arcPoints.push_back(q.x);
        arcPoints.push_back(q.y);
    }
    c.Polyline(arcPoints, 0xffffff, .92f * opacity, 1.f * unit);
}

Tonearm VinylTonearm(WidgetRect disc, float phase, float jitterDeg) {
    const float r = disc.width * .5f;
    const float cx = disc.x + r, cy = disc.y + r;
    const float px = (RefPivotX - RefCenterX) / RefArmRadius;
    const float py = (RefPivotY - RefCenterY) / RefArmRadius;
    const RefPoint pivot{cx + px * r, cy + py * r};
    const float reach = RefArmReach() / RefArmRadius * r;
    const float groovePhi = RefArmPlayPhi();
    const float phi = RefRestPhi + (groovePhi - RefRestPhi) * phase + jitterDeg * Pi / 180.f;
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
