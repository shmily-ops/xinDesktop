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
Tonearm VinylTonearm(WidgetRect disc, bool square, bool loaded, float progress) {
    const float r = disc.width / 2;
    const float cx = disc.x + r, cy = disc.y + r;
    const float px = (square ? .89f : .97f) * r, py = -(square ? 1.14f : .98f) * r;
    Tonearm arm{{cx + px, cy + py}, {disc.x + disc.width + .07f * r, cy + .24f * r}};
    if (!loaded) return arm;
    arm.grooveRadius = r * (.86f - .24f * progress);
    // Two circles intersect where the needle touches: the groove around the
    // record centre and the tonearm's fixed reach from its pivot.
    const float pivotDistance = std::hypot(px, py), reach = (square ? 1.85f : 1.68f) * r;
    const float theta = std::atan2(px, -py) + std::acos(std::clamp(
        (pivotDistance * pivotDistance + arm.grooveRadius * arm.grooveRadius - reach * reach) /
        (2.f * pivotDistance * arm.grooveRadius), -1.f, 1.f));
    arm.angle = theta * 180.f / Pi;
    arm.tip = {cx + std::sin(theta) * arm.grooveRadius, cy - std::cos(theta) * arm.grooveRadius};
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
    const auto arm=VinylTonearm(art,record.square,record.loaded,std::clamp(record.progress,0.f,1.f));
    const bool lit=record.playing&&arm.grooveRadius>0;
    if(lit) {
        const float half=arm.grooveRadius*GrooveTrailPixels/(2*GrooveTrailRadius);
        c.RotatedImage(GrooveTrail(),{cx-half,cy-half,2*half,2*half},arm.angle,0,opacity);
    }
    DrawTonearm(c,arm,k,lit,opacity);
}
}
