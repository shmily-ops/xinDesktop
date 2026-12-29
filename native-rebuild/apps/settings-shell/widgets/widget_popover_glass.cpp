#include "apps/settings-shell/widgets/widget_popover_glass.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace lume::remake {
namespace {
using Microsoft::WRL::ComPtr;
using D2D1::ColorF;

// Sample only the rectangle behind the popup, before showing its HWND. Keep
// just a small blurred texture for the lifetime of this one menu.
ComPtr<ID2D1BitmapBrush> Frost(ID2D1RenderTarget* target, const RECT& rect) {
    const auto size = target->GetSize();
    const int w = static_cast<int>(std::ceil(size.width / 4.f));
    const int h = static_cast<int>(std::ceil(size.height / 4.f));
    platform::windows::LayeredSurface sample;
    if (!sample.EnsureSize(w, h)) return {};
    HDC desktop = GetDC(nullptr);
    if (!desktop) return {};
    SetStretchBltMode(sample.Dc(), HALFTONE);
    SetBrushOrgEx(sample.Dc(), 0, 0, nullptr);
    const BOOL captured = StretchBlt(sample.Dc(), 0, 0, w, h, desktop, rect.left, rect.top,
        rect.right - rect.left, rect.bottom - rect.top, SRCCOPY | CAPTUREBLT);
    ReleaseDC(nullptr, desktop);
    if (!captured) return {};
    GdiFlush();
    auto* pixels = sample.Pixels();
    std::vector<UINT32> scratch(w * h);
    // Separable box filters, clamping the edges to avoid a dark fringe.
    const auto pass = [](const UINT32* src, UINT32* dst, int lines, int count, int stride, int step) {
        constexpr int radius = 4, taps = 2 * radius + 1;
        for (int i = 0; i < lines; ++i) {
            int r = 0, g = 0, b = 0;
            auto add = [&](int x, int weight) {
                const auto p = src[i * stride + std::clamp(x, 0, count - 1) * step];
                r += int((p >> 16) & 255) * weight;
                g += int((p >> 8) & 255) * weight;
                b += int(p & 255) * weight;
            };
            for (int x = -radius; x <= radius; ++x) add(x, 1);
            for (int x = 0; x < count; ++x) {
                dst[i * stride + x * step] = 0xff000000u | ((r / taps) << 16) | ((g / taps) << 8) | (b / taps);
                add(x - radius, -1);
                add(x + radius + 1, 1);
            }
        }
    };
    for (int i = 0; i < 2; ++i) {
        pass(pixels, scratch.data(), h, w, w, 1);
        pass(scratch.data(), pixels, w, h, 1, w);
    }
    ComPtr<ID2D1Bitmap> bitmap;
    const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(
        DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(target->CreateBitmap(D2D1::SizeU(w, h), pixels, w * 4, props, &bitmap))) return {};
    ComPtr<ID2D1BitmapBrush> brush;
    if (FAILED(target->CreateBitmapBrush(bitmap.Get(), &brush))) return {};
    brush->SetTransform(D2D1::Matrix3x2F::Scale(size.width / w, size.height / h));
    return brush;
}
}

ComPtr<ID2D1PathGeometry> PopoverGlass::Outline(SettingsCanvas& canvas, D2D1_RECT_F body, bool pointsToStart,
    float tip, bool horizontalEdge, D2D1_POINT_2F& tipPosition) {
    ComPtr<ID2D1Factory> factory;
    canvas.target->GetFactory(&factory);
    ComPtr<ID2D1PathGeometry> outline;
    ComPtr<ID2D1GeometrySink> path;
    if (FAILED(factory->CreatePathGeometry(&outline)) || FAILED(outline->Open(&path))) return {};
    const float a = body.left, b = body.right, c = body.bottom, top = body.top, r = 19.f;
    auto line = [&](float x, float y) { path->AddLine({x, y}); };
    auto corner = [&](float x, float y) {
        path->AddArc(D2D1::ArcSegment({x, y}, {r, r}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    };
    auto notch = [&](float edge, float outward) {
        const float direction = horizontalEdge ? -outward : outward;
        const auto point = [&](float along, float depth) {
            const float offset = tip + direction * along;
            const float normal = edge + outward * depth;
            return horizontalEdge ? D2D1::Point2F(offset, normal) : D2D1::Point2F(normal, offset);
        };
        tipPosition = point(0, 9);
        path->AddLine(point(-13, 0));
        path->AddBezier(D2D1::BezierSegment(point(-8, 0), point(-4, 9), tipPosition));
        path->AddBezier(D2D1::BezierSegment(point(4, 9), point(8, 0), point(13, 0)));
    };
    path->BeginFigure({a + r, top}, D2D1_FIGURE_BEGIN_FILLED);
    if (horizontalEdge && pointsToStart) notch(top, -1);
    line(b - r, top); corner(b, top + r);
    if (!horizontalEdge && !pointsToStart) notch(b, 1);
    line(b, c - r); corner(b - r, c);
    if (horizontalEdge && !pointsToStart) notch(c, 1);
    line(a + r, c); corner(a, c - r);
    if (!horizontalEdge && pointsToStart) notch(a, -1);
    line(a, top + r); corner(a + r, top);
    path->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(path->Close())) return {};
    return outline;
}

bool PopoverGlass::Prepare(SettingsCanvas& canvas, const RECT& screen, bool pointsToStart, float tip, bool horizontalEdge) {
    const auto size = canvas.target->GetSize();
    outline_ = Outline(canvas, {Margin,Margin,size.width-Margin,size.height-Margin},
        pointsToStart, tip, horizontalEdge, tipPosition_);
    if (!outline_) return false;
    backdrop_ = Frost(canvas.target.Get(), screen);
    const D2D1_GRADIENT_STOP stops[] = {{0, ColorF(0xffffff, .22f)}, {1, ColorF(0xece6fa, .02f)}};
    ComPtr<ID2D1GradientStopCollection> colors;
    if (SUCCEEDED(canvas.target->CreateGradientStopCollection(stops, 2, &colors)))
        canvas.target->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(
            {0, 0}, {size.width * .28f, size.height}), colors.Get(), &sheen_);
    return true;
}

void PopoverGlass::Paint(SettingsCanvas& canvas) const {
    auto* target = canvas.target.Get();
    const auto size = target->GetSize();
    for (int i = 1; i <= 12; ++i) {
        const float edge = Margin - i;
        canvas.FillRoundRect(edge, edge + 3, size.width - edge, size.height - edge + 3,
            19.f + i, ColorF(0x180e28, .031f - i * .0024f));
    }
    if (backdrop_) target->FillGeometry(outline_.Get(), backdrop_.Get());
    canvas.SetBrush(ColorF(0xf8f6ff, backdrop_ ? .59f : .94f));
    target->FillGeometry(outline_.Get(), canvas.brush.Get());
    if (sheen_) target->FillGeometry(outline_.Get(), sheen_.Get());
    canvas.SetBrush(ColorF(0x30203d, .25f));
    target->DrawGeometry(outline_.Get(), canvas.brush.Get(), 1.1f);
    const float inset = Margin + 9;
    canvas.FillRoundRect(inset, inset, size.width - inset, size.height - inset, 12.f, ColorF(0xffffff, .35f));
    canvas.DrawRoundRect(inset, inset, size.width - inset, size.height - inset, 12.f, ColorF(0xffffff, .19f), .8f);
}
}
