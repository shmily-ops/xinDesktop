#pragma once
#include "apps/settings-shell/ui/settings_canvas.h"
#include <algorithm>
#include <string_view>

namespace lume::remake::membership {
inline void Emblem(SettingsCanvas& canvas, float x, float y, float edge) {
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    canvas.target->GetFactory(&factory);
    const auto facet = [&](std::initializer_list<D2D1_POINT_2F> points, UINT32 color) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (!factory || FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return;
        auto at = points.begin();
        sink->BeginFigure(D2D1::Point2F(x + at->x * edge, y + at->y * edge), D2D1_FIGURE_BEGIN_FILLED);
        while (++at != points.end()) sink->AddLine(D2D1::Point2F(x + at->x * edge, y + at->y * edge));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) {
            canvas.SetBrush(D2D1::ColorF(color));
            canvas.target->FillGeometry(path.Get(), canvas.brush.Get());
        }
    };
    facet({{.04f,.23f},{.3f,.47f},{.5f,.09f},{.5f,.79f},{.18f,.79f}},0xE4AA55);
    facet({{.5f,.09f},{.71f,.47f},{.96f,.23f},{.82f,.79f},{.5f,.79f}},0xC78A37);
    canvas.FillRoundRect(x + edge * .18f, y + edge * .86f,
        x + edge * .82f, y + edge * .96f, edge * .035f, D2D1::ColorF(0xBE8231));
}

inline constexpr float BadgeWidth = 46.f;
inline void Badge(SettingsCanvas& canvas, float x, float y) {
    canvas.FillRoundRect(x, y, x + BadgeWidth, y + 19, 9.5f, D2D1::ColorF(0x30343A));
    Emblem(canvas, x + 5, y + 3.5f, 12);
    canvas.Text(L"VIP", canvas.noteCentered.Get(), x + 18, y, x + BadgeWidth - 3, y + 19,
        D2D1::ColorF(0xF4D49C));
}

inline std::wstring Status(bool active, std::wstring_view expiresAt, std::string_view language) {
    if (!active) return language == "en" ? L"No active membership" :
        language == "zh-TW" ? L"尚未開通會員" : L"尚未开通会员";
    if (expiresAt.empty()) return language == "en" ? L"VIP member · Lifetime" :
        language == "zh-TW" ? L"VIP 會員，永久有效" : L"VIP 会员，永久有效";
    const auto date = std::wstring(expiresAt.substr(0, 10));
    return language == "en" ? L"VIP member · Expires " + date :
        language == "zh-TW" ? L"VIP 會員，" + date + L" 到期" : L"VIP 会员，" + date + L" 到期";
}
}
