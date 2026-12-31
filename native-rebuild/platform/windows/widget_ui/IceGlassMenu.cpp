#include "platform/windows/widget_ui/IceGlassMenu.h"
#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/material/glass_scope.h"
#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

namespace lume::platform::windows {
namespace {
using Icon = IceGlassMenu::Icon;
using Item = IceGlassMenu::Item;
using Result = IceGlassMenu::Result;
using Options = IceGlassMenu::Options;

constexpr wchar_t kMenuClass[] = L"IceGlassMenuWindow";
constexpr int kHoverSubmenuTimer = 1;
constexpr UINT kSubmenuDelayMs = 180;

struct MenuState {
    HWND hwnd = nullptr;
    HWND owner = nullptr;
    Options options;
    std::vector<Item> items;
    std::vector<WidgetRect> rows;
    float width = 224.f;
    float height = 0.f;
    float headerHeight = 0.f;
    float rowsTop = 4.f;
    float scale = 1.f;
    unsigned dpi = 96;
    bool glass = false;
    bool highContrast = false;
    bool submenu = false;
    bool childOpen = false;
    bool done = false;
    int hover = -1;
    int pressed = -1;
    Result result;
    WidgetCanvas canvas;
    LayeredSurface surface;
    WidgetMaterialRuntime material;
};

Result ShowInternal(HWND owner, POINT point, const Options& options, std::vector<Item> items,
                    bool submenu, unsigned inheritedDpi = 0);

bool HighContrastOn() {
    HIGHCONTRASTW contrast{sizeof(contrast)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

UINT DpiFor(HWND owner) {
    if (owner) {
        if (const UINT dpi = GetDpiForWindow(owner)) return dpi;
    }
    HDC dc = GetDC(nullptr);
    const UINT dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return dpi ? dpi : 96;
}

std::uint32_t SystemRgb(int index) {
    const COLORREF color = GetSysColor(index);
    return (static_cast<std::uint32_t>(GetRValue(color)) << 16) |
           (static_cast<std::uint32_t>(GetGValue(color)) << 8) |
           static_cast<std::uint32_t>(GetBValue(color));
}

std::wstring FitText(WidgetCanvas& canvas, const std::wstring& text, float maxWidth,
                     float size, WidgetTextWeight weight) {
    if (text.empty() || maxWidth <= 0.f) return {};
    if (canvas.MeasureText(text, size, weight) <= maxWidth) return text;
    std::wstring trimmed = text;
    const std::wstring ellipsis = L"…";
    while (trimmed.size() > 1 &&
           canvas.MeasureText(trimmed + ellipsis, size, weight) > maxWidth)
        trimmed.pop_back();
    return trimmed + ellipsis;
}

std::vector<Item> SanitizeItems(std::vector<Item> input) {
    std::vector<Item> items;
    items.reserve(input.size());
    for (auto& item : input) {
        if (item.separator) {
            if (items.empty() || items.back().separator) continue;
            items.push_back(std::move(item));
            continue;
        }
        if (item.label.empty() && item.children.empty()) continue;
        items.push_back(std::move(item));
    }
    while (!items.empty() && items.back().separator) items.pop_back();
    return items;
}

void DrawActionIcon(WidgetCanvas& canvas, Icon icon, float boxX, float boxY, float box,
                    std::uint32_t rgb, float alpha) {
    const float x = boxX, y = boxY, s = box;
    const float cx = x + s * .5f, cy = y + s * .5f;
    const float stroke = 1.6f;
    const float line = 1.5f;
    switch (icon) {
    case Icon::None: break;
    case Icon::Open:
        canvas.Polyline({x + 9, y + 3, x + 3, y + 3, x + 3, y + 13,
                         x + 13, y + 13, x + 13, y + 7}, rgb, alpha, stroke);
        canvas.Polyline({x + 7, y + 9, x + 13, y + 3}, rgb, alpha, stroke);
        canvas.Polyline({x + 8.5f, y + 3, x + 13, y + 3, x + 13, y + 7.5f},
                        rgb, alpha, stroke);
        break;
    case Icon::NewWindow:
        canvas.OutlineRounded({x + 2.5f, y + 3.5f, s - 5.f, s - 5.f}, 2.f, rgb, stroke, alpha);
        canvas.Line(cx - 3.f, cy, cx + 3.f, cy, rgb, alpha, line);
        canvas.Line(cx, cy - 3.f, cx, cy + 3.f, rgb, alpha, line);
        break;
    case Icon::Pin:
        canvas.Ellipse({cx - 4.f, y + 2.f, 8.f, 8.f}, rgb, alpha);
        canvas.Line(cx, y + 9.f, cx, y + 15.f, rgb, alpha, stroke);
        break;
    case Icon::Unpin:
        canvas.Ellipse({cx - 4.f, y + 2.f, 8.f, 8.f}, rgb, alpha * .8f);
        canvas.Line(cx, y + 9.f, cx, y + 15.f, rgb, alpha * .8f, stroke);
        canvas.Line(x + 3.f, y + 13.f, x + 13.f, y + 3.f, rgb, alpha, stroke);
        break;
    case Icon::Reveal:
        canvas.Polyline({x + 2.f, y + 5.f, x + 2.f, y + 13.f, x + 14.f, y + 13.f,
                         x + 14.f, y + 6.f, x + 8.f, y + 6.f, x + 6.5f, y + 4.f,
                         x + 2.f, y + 4.f, x + 2.f, y + 5.f}, rgb, alpha, stroke);
        break;
    case Icon::More:
        canvas.Ellipse({cx - 6.f, cy - 1.2f, 2.4f, 2.4f}, rgb, alpha);
        canvas.Ellipse({cx - 1.2f, cy - 1.2f, 2.4f, 2.4f}, rgb, alpha);
        canvas.Ellipse({cx + 3.6f, cy - 1.2f, 2.4f, 2.4f}, rgb, alpha);
        break;
    case Icon::Minimize:
        canvas.Line(x + 3.f, y + 12.f, x + 13.f, y + 12.f, rgb, alpha, 1.8f);
        break;
    case Icon::Close:
        canvas.Line(x + 4.f, y + 4.f, x + 12.f, y + 12.f, rgb, alpha, stroke);
        canvas.Line(x + 12.f, y + 4.f, x + 4.f, y + 12.f, rgb, alpha, stroke);
        break;
    case Icon::EndTask:
        canvas.AnnularSector(cx, cy + .8f, 4.f, 5.4f, 0.f, 360.f, rgb, alpha);
        canvas.Line(cx, y + 1.5f, cx, cy + 1.f, rgb, alpha, 1.9f);
        break;
    case Icon::Copy:
        canvas.OutlineRounded({x + 5.f, y + 2.5f, s - 8.f, s - 8.f}, 2.f, rgb, stroke, alpha);
        canvas.OutlineRounded({x + 2.5f, y + 5.5f, s - 8.f, s - 8.f}, 2.f, rgb, stroke, alpha);
        break;
    case Icon::Shield:
        canvas.Polyline({cx, y + 2.f, x + 12.f, y + 4.8f, x + 12.f, y + 9.f,
                         cx, y + 14.f, x + 4.f, y + 9.f, x + 4.f, y + 4.8f,
                         cx, y + 2.f}, rgb, alpha, stroke);
        break;
    case Icon::Properties:
        for (const float row : {4.f, 8.f, 12.f})
            canvas.Line(x + 2.f, y + row, x + 14.f, y + row, rgb, alpha * .9f, 1.3f);
        canvas.Ellipse({x + 5.f, y + 4.f - 1.7f, 3.4f, 3.4f}, rgb, alpha);
        canvas.Ellipse({x + 10.f, y + 8.f - 1.7f, 3.4f, 3.4f}, rgb, alpha);
        canvas.Ellipse({x + 6.f, y + 12.f - 1.7f, 3.4f, 3.4f}, rgb, alpha);
        break;
    }
}

bool MaterialFailed(const MenuState& state) {
    // Initialized-but-waiting-for-first-frame also reports TransparentFallback;
    // only a genuine load/worker failure should replace the glass with solid.
    return state.material.Status().failed != 0;
}

void UpdateMaterial(MenuState& state) {
    if (!state.hwnd || !state.glass) {
        if (state.material.State() != WidgetMaterialState::Detached) state.material.Detach();
        return;
    }
    IceMaterialParameters parameters{};
    parameters.size = sizeof(parameters);
    parameters.owner = state.hwnd;
    parameters.frosted = state.options.frosted ? 1U : 0U;
    parameters.opticalProfile = 3U;  // Dock's cool-tinted frosted profile; liquid ignores it.
    parameters.lightForeground = 1U;
    parameters.studioScope = glass_scope::Dock;
    parameters.cornerRadius = std::max(.001f, state.options.cornerRadius);
    parameters.reducedMotion = state.options.reducedMotion ? 1U : 0U;
    parameters.contactX = -.62f;
    parameters.contactY = -.85f;
    if (state.material.State() == WidgetMaterialState::Detached) state.material.Attach(parameters);
    else state.material.Update(parameters);
}

void Label(WidgetCanvas& canvas, const std::wstring& text, WidgetRect bounds, float size,
           std::uint32_t rgb, float alpha, WidgetTextWeight weight,
           WidgetTextAlign align = WidgetTextAlign::Left, float shadow = .55f) {
    if (shadow > 0.f)
        canvas.Text(text, {bounds.x + .7f, bounds.y + 1.0f, bounds.width, bounds.height}, size,
                    0x03050A, alpha * shadow, weight, align);
    canvas.Text(text, bounds, size, rgb, alpha, weight, align);
}
void Paint(MenuState& state) {
    if (!state.hwnd) return;
    const float w = state.width, h = state.height;
    if (!state.canvas.Begin(w, h, state.dpi)) return;
    const float radius = std::clamp(state.options.cornerRadius, 0.f, std::min(w, h) * .5f);
    const bool highContrast = state.highContrast;
    const bool acrylicBody = state.options.acrylic && !state.options.solid && !highContrast;
    const bool glassBody = state.glass && !MaterialFailed(state);

    if (highContrast) {
        state.canvas.Rounded({0.f, 0.f, w, h}, 0.f, SystemRgb(COLOR_MENU), 1.f);
        state.canvas.OutlineRounded({.5f, .5f, w - 1.f, h - 1.f}, 0.f,
                                    SystemRgb(COLOR_WINDOWFRAME), 1.f, 1.f);
    } else if (acrylicBody) {
        // Acrylic follows the Dock's own acrylic pane instead of collapsing to
        // an opaque menu body.
        PaintAcrylic(state.canvas, state.hwnd, glass_scope::Dock, {0.f, 0.f, w, h}, radius);
        state.canvas.OutlineRounded({.5f, .5f, w - 1.f, h - 1.f}, std::max(1.f, radius - .5f),
                                    0xFFFFFF, 1.f, .18f);
        state.canvas.Line(radius, 1.f, w - radius, 1.f, 0xFFFFFF, .24f, 1.f);
    } else if (glassBody) {
        // The real blur/refraction comes from IceGlass behind this layered
        // content. A stronger dark tint gives white text a stable contrast
        // floor over bright snow/white wallpapers without flattening the
        // glass into an opaque panel.
        state.canvas.Rounded({0.f, 0.f, w, h}, radius, 0x0C0F16, .60f);
        state.canvas.OutlineRounded({.5f, .5f, w - 1.f, h - 1.f}, std::max(1.f, radius - .5f),
                                    0xFFFFFF, 1.f, .20f);
        state.canvas.Line(radius, 1.f, w - radius, 1.f, 0xFFFFFF, .28f, 1.f);
    } else {
        state.canvas.Rounded({0.f, 0.f, w, h}, radius, 0x181A22, .94f);
        state.canvas.OutlineRounded({.5f, .5f, w - 1.f, h - 1.f}, std::max(1.f, radius - .5f),
                                    0xFFFFFF, 1.f, .14f);
        state.canvas.Line(radius, 1.f, w - radius, 1.f, 0xFFFFFF, .16f, 1.f);
    }

    const std::uint32_t foreground = highContrast ? SystemRgb(COLOR_MENUTEXT) : 0xFFFFFF;
    const std::uint32_t secondary = highContrast ? SystemRgb(COLOR_MENUTEXT) : 0xC9CEDB;
    const std::uint32_t danger = highContrast ? SystemRgb(COLOR_MENUTEXT) : 0xFF7A7A;
    const std::uint32_t highlightText = highContrast ? SystemRgb(COLOR_HIGHLIGHTTEXT) : foreground;
    const float shadow = highContrast ? 0.f : .55f;

    const float titleX = 42.f;
    if (!state.options.title.empty() || !state.options.subtitle.empty()) {
        if (state.options.icon) {
            state.canvas.ImageBitmap(state.options.icon, {12.f, 4.f + (state.headerHeight - 20.f) * .5f,
                                                        20.f, 20.f}, 1.f, 5.f, false);
        } else if (!state.options.title.empty()) {
            state.canvas.Rounded({12.f, 4.f + (state.headerHeight - 20.f) * .5f, 20.f, 20.f},
                                 5.f, highContrast ? SystemRgb(COLOR_HIGHLIGHT) : 0x3A3E4A, 1.f);
            const std::wstring initial = state.options.title.substr(0, 1);
            state.canvas.Text(initial, {12.f, 4.f + (state.headerHeight - 20.f) * .5f, 20.f, 20.f},
                              11.f, highContrast ? SystemRgb(COLOR_HIGHLIGHTTEXT) : 0xFFFFFF,
                              1.f, WidgetTextWeight::Semibold, WidgetTextAlign::Center);
        }
        const float maxText = std::max(0.f, w - titleX - 12.f);
        if (!state.options.subtitle.empty()) {
            const std::wstring title = FitText(state.canvas, state.options.title, maxText, 13.5f,
                                               WidgetTextWeight::Semibold);
            Label(state.canvas, title, {titleX, 4.f + 5.f, maxText, 18.f}, 13.5f, foreground, 1.f,
                  WidgetTextWeight::Semibold, WidgetTextAlign::Left, shadow);
            const std::wstring subtitle = FitText(state.canvas, state.options.subtitle, maxText, 11.f,
                                                  WidgetTextWeight::Normal);
            Label(state.canvas, subtitle, {titleX, 4.f + 23.f, maxText, 14.f}, 11.f, secondary, .96f,
                  WidgetTextWeight::Normal, WidgetTextAlign::Left, shadow * .87f);
        } else {
            const std::wstring title = FitText(state.canvas, state.options.title, maxText, 13.5f,
                                               WidgetTextWeight::Semibold);
            Label(state.canvas, title, {titleX, 4.f, maxText, state.headerHeight}, 13.5f, foreground, 1.f,
                  WidgetTextWeight::Semibold, WidgetTextAlign::Left, shadow);
        }
        if (!state.items.empty()) {
            const float dividerY = 4.f + state.headerHeight + 4.5f;
            state.canvas.Line(12.f, dividerY, w - 12.f, dividerY, 0xFFFFFF, .15f, 1.f);
        }
    }

    for (std::size_t i = 0; i < state.items.size() && i < state.rows.size(); ++i) {
        const auto& item = state.items[i];
        const auto& row = state.rows[i];
        if (item.separator) {
            state.canvas.Line(12.f, row.y + row.height * .5f, w - 12.f, row.y + row.height * .5f,
                              0xFFFFFF, .15f, 1.f);
            continue;
        }
        const bool hot = state.hover == static_cast<int>(i) && item.enabled;
        const bool down = hot && state.pressed == static_cast<int>(i);
        if (hot) {
            const std::uint32_t pill = highContrast ? SystemRgb(COLOR_HIGHLIGHT) :
                item.danger ? 0xFF453A : 0xFFFFFF;
            const float pillAlpha = highContrast ? 1.f : item.danger ? .20f : down ? .20f : .14f;
            state.canvas.Rounded({4.f, row.y + 2.f, w - 8.f, 28.f}, 8.f, pill, pillAlpha);
        }
        const float alpha = item.enabled ? 1.f : .42f;
        const std::uint32_t ink = highContrast ? (hot ? highlightText : foreground) :
                                               (item.danger ? danger : foreground);
        const std::uint32_t iconInk = highContrast && hot ? highlightText : ink;
        const float iconX = 14.f, iconY = row.y + 8.f, iconBox = 16.f;
        if (item.checked) {
            state.canvas.Polyline({18.f, row.y + 17.f, 22.f, row.y + 21.f, 29.f, row.y + 12.f},
                                  iconInk, alpha, 1.8f);
        } else if (item.icon != Icon::None) {
            DrawActionIcon(state.canvas, item.icon, iconX, iconY, iconBox, iconInk, alpha);
        }
        const bool children = !item.children.empty();
        const float maxLabel = std::max(0.f, w - 42.f - (children ? 22.f : 0.f) - 12.f);
        const std::wstring label = FitText(state.canvas, item.label, maxLabel, 13.f, WidgetTextWeight::Normal);
        Label(state.canvas, label, {42.f, row.y, maxLabel, row.height}, 13.f, ink, alpha,
              WidgetTextWeight::Normal, WidgetTextAlign::Left, shadow);
        if (children) {
            const float cx = w - 20.f, cy = row.y + row.height * .5f;
            state.canvas.Polyline({cx - 1.5f, cy - 4.f, cx + 2.5f, cy, cx - 1.5f, cy + 4.f},
                                  iconInk, alpha * .86f, 1.5f);
        }
    }

    if (!state.canvas.Finish(state.surface) || !state.surface.PresentFrame(state.hwnd)) return;
    if (state.glass) {
        UpdateMaterial(state);
        if (MaterialFailed(state)) {
            state.glass = false;
            Paint(state);
        }
    }
}

int HitTest(MenuState* state, POINT clientPoint) {
    if (!state) return -1;
    const float x = static_cast<float>(clientPoint.x) / state->scale;
    const float y = static_cast<float>(clientPoint.y) / state->scale;
    for (std::size_t i = 0; i < state->items.size() && i < state->rows.size(); ++i) {
        const auto& item = state->items[i];
        if (item.separator || !item.enabled) continue;
        const auto& row = state->rows[i];
        if (x >= row.x && x < row.x + row.width && y >= row.y && y < row.y + row.height)
            return static_cast<int>(i);
    }
    return -1;
}

void MoveHover(MenuState* state, int direction, bool home, bool end) {
    if (!state || state->items.empty()) return;
    const int count = static_cast<int>(state->items.size());
    int next = state->hover;
    if (home) next = -1;
    else if (end) next = count;
    else if (next < 0) next = direction > 0 ? -1 : count;
    for (int step = 0; step < count; ++step) {
        next = (next + direction + count) % count;
        const auto& item = state->items[next];
        if (item.separator || !item.enabled) continue;
        if (next != state->hover) {
            state->hover = next;
            state->pressed = -1;
            Paint(*state);
        }
        return;
    }
}

void OpenSubmenu(MenuState* state, int index) {
    if (!state || state->childOpen || index < 0 ||
        index >= static_cast<int>(state->items.size())) return;
    const auto& item = state->items[index];
    if (!item.enabled || item.children.empty()) return;
    state->childOpen = true;
    KillTimer(state->hwnd, kHoverSubmenuTimer);
    RECT windowRect{};
    GetWindowRect(state->hwnd, &windowRect);
    POINT anchor{windowRect.right - 2,
                 windowRect.top + static_cast<LONG>(std::lround(state->rows[index].y * state->scale))};
    Options submenuOptions = state->options;
    submenuOptions.title.clear();
    submenuOptions.subtitle.clear();
    submenuOptions.icon.reset();
    const Result selected = ShowInternal(state->hwnd, anchor, submenuOptions, item.children,
                                         true, state->dpi);
    state->childOpen = false;
    if (selected.command) {
        state->result = selected;
        state->done = true;
    } else if (IsWindow(state->hwnd)) {
        SetCapture(state->hwnd);
        ForegroundLease::TakeForeground(state->hwnd);
    }
}

LRESULT CALLBACK MenuWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<MenuState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        state = static_cast<MenuState*>(create->lpCreateParams);
        if (state) {
            state->hwnd = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        }
    }
    if (!state) return DefWindowProcW(window, message, wParam, lParam);

    switch (message) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        state->hwnd = nullptr;
        return 0;
    case WM_CAPTURECHANGED:
        if (reinterpret_cast<HWND>(lParam) != window && !state->childOpen) state->done = true;
        return 0;
    case WM_ACTIVATEAPP:
        if (!wParam) state->done = true;
        return 0;
    case WM_CANCELMODE:
    case WM_CLOSE:
    case WM_DESTROY:
        state->done = true;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        TrackMouseEvent(&track);
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const int hover = HitTest(state, point);
        if (hover != state->hover) {
            state->hover = hover;
            state->pressed = -1;
            KillTimer(window, kHoverSubmenuTimer);
            if (hover >= 0 && !state->items[hover].children.empty())
                SetTimer(window, kHoverSubmenuTimer, kSubmenuDelayMs, nullptr);
            Paint(*state);
        } else if (hover >= 0 && !state->items[hover].children.empty() &&
                   !state->childOpen) {
            // A stationary pointer still gets the delayed submenu.
            if (SetTimer(window, kHoverSubmenuTimer, kSubmenuDelayMs, nullptr) == 0)
                KillTimer(window, kHoverSubmenuTimer);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (state->childOpen) return 0;
        KillTimer(window, kHoverSubmenuTimer);
        if (state->hover != -1 || state->pressed != -1) {
            state->hover = -1;
            state->pressed = -1;
            Paint(*state);
        }
        return 0;
    case WM_TIMER:
        if (wParam == kHoverSubmenuTimer) {
            KillTimer(window, kHoverSubmenuTimer);
            if (state->hover >= 0 && !state->childOpen &&
                !state->items[state->hover].children.empty())
                OpenSubmenu(state, state->hover);
        }
        return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        RECT client{};
        GetClientRect(window, &client);
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (!PtInRect(&client, point)) {
            state->done = true;
            return 0;
        }
        if (message == WM_LBUTTONDOWN) {
            state->pressed = HitTest(state, point);
            if (state->pressed >= 0) Paint(*state);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const int index = HitTest(state, point);
        if (state->pressed != index) {
            state->pressed = -1;
            return 0;
        }
        state->pressed = -1;
        if (index < 0) return 0;
        const auto& item = state->items[index];
        if (!item.children.empty()) {
            OpenSubmenu(state, index);
            return 0;
        }
        if (item.command) {
            state->result = {item.command, item.window};
            state->done = true;
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (wParam == VK_ESCAPE) {
            state->done = true;
            return 0;
        }
        if (wParam == VK_LEFT && state->submenu) {
            state->done = true;
            return 0;
        }
        if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_HOME || wParam == VK_END) {
            const int direction = (wParam == VK_UP || wParam == VK_END) ? -1 : 1;
            MoveHover(state, direction, wParam == VK_HOME, wParam == VK_END);
            return 0;
        }
        if ((wParam == VK_RETURN || wParam == VK_SPACE || wParam == VK_RIGHT) &&
            state->hover >= 0) {
            const auto& item = state->items[state->hover];
            if (!item.children.empty()) {
                if (wParam != VK_SPACE) OpenSubmenu(state, state->hover);
            } else if (item.command && wParam != VK_RIGHT) {
                state->result = {item.command, item.window};
                state->done = true;
            }
            return 0;
        }
        break;
    }
    default:
        if (message == IceMaterialStatusChangedMessage) {
            if (state->glass && MaterialFailed(*state)) {
                state->glass = false;
                Paint(*state);
            }
            return 0;
        }
        if (message == LumeAcrylicChangedMessage) {
            if (state->options.acrylic && !state->options.solid && !state->highContrast)
                Paint(*state);
            return 0;
        }
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterMenuClass() {
    static bool registered = false;
    if (registered) return true;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = MenuWindowProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kMenuClass;
    registered = RegisterClassExW(&windowClass) != 0 ||
                 GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    return registered;
}

Result ShowInternal(HWND owner, POINT point, const Options& options, std::vector<Item> items,
                    bool submenu, unsigned inheritedDpi) {
    Result empty;
    if (!IsWindow(owner)) return empty;
    if (!RegisterMenuClass()) return empty;
    items = SanitizeItems(std::move(items));
    if (items.empty()) return empty;

    MenuState state;
    state.owner = owner;
    state.options = options;
    state.items = std::move(items);
    state.submenu = submenu;
    state.dpi = inheritedDpi ? inheritedDpi : DpiFor(owner);
    state.scale = static_cast<float>(state.dpi) / 96.f;
    state.highContrast = HighContrastOn();
    state.glass = !options.solid && !options.acrylic && !state.highContrast;

    // Measure in DIPs at 96 DPI; the canvas scales when actually painted.
    WidgetCanvas measure;
    measure.Begin(400.f, 1200.f, 96);
    const bool hasHeader = !state.options.title.empty() || !state.options.subtitle.empty();
    state.headerHeight = hasHeader ? (state.options.subtitle.empty() ? 36.f : 42.f) : 0.f;
    const float titleWidth = state.options.title.empty() ? 0.f :
        std::min(measure.MeasureText(state.options.title, 13.5f, WidgetTextWeight::Semibold), 250.f);
    const float subtitleWidth = state.options.subtitle.empty() ? 0.f :
        std::min(measure.MeasureText(state.options.subtitle, 11.f, WidgetTextWeight::Normal), 250.f);
    float requiredWidth = hasHeader ? 42.f + std::max(titleWidth, subtitleWidth) + 12.f : 0.f;
    for (const auto& item : state.items) {
        if (item.separator) continue;
        const float label = std::min(measure.MeasureText(item.label, 13.f, WidgetTextWeight::Normal), 260.f);
        const float rowWidth = 12.f + 20.f + 8.f + label + (item.children.empty() ? 0.f : 20.f) + 12.f;
        requiredWidth = std::max(requiredWidth, rowWidth);
    }
    state.width = std::clamp(requiredWidth, 224.f, 340.f);
    state.rowsTop = 4.f + state.headerHeight + (hasHeader && !state.items.empty() ? 9.f : 0.f);
    float y = state.rowsTop;
    state.rows.reserve(state.items.size());
    for (const auto& item : state.items) {
        const float rowHeight = item.separator ? 9.f : 32.f;
        state.rows.push_back({0.f, y, state.width, rowHeight});
        y += rowHeight;
    }
    state.height = y + 4.f;

    const int widthPx = static_cast<int>(
        std::max<long>(1L, static_cast<long>(std::lround(state.width * state.scale))));
    const int heightPx = static_cast<int>(
        std::max<long>(1L, static_cast<long>(std::lround(state.height * state.scale))));
    MONITORINFO monitor{sizeof(monitor)};
    const HMONITOR monitorHandle = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(monitorHandle, &monitor)) {
        monitor.rcWork = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    const int workLeft = static_cast<int>(monitor.rcWork.left);
    const int workTop = static_cast<int>(monitor.rcWork.top);
    const int workRight = static_cast<int>(monitor.rcWork.right);
    const int workBottom = static_cast<int>(monitor.rcWork.bottom);
    const int anchorX = static_cast<int>(point.x);
    const int anchorY = static_cast<int>(point.y);
    int x = anchorX, yPx = anchorY;
    if (submenu) {
        RECT parentRect{};
        GetWindowRect(owner, &parentRect);
        if (x + widthPx > workRight)
            x = static_cast<int>(parentRect.left) - widthPx +
                static_cast<int>(std::lround(2.f * state.scale));
    } else if (x + widthPx > workRight) {
        x = anchorX - widthPx;
    }
    if (yPx + heightPx > workBottom) yPx = anchorY - heightPx;
    x = std::clamp(x, workLeft, std::max(workLeft, workRight - widthPx));
    yPx = std::clamp(yPx, workTop, std::max(workTop, workBottom - heightPx));

    state.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                 kMenuClass, L"", WS_POPUP, x, yPx, widthPx, heightPx,
                                 owner, nullptr, GetModuleHandleW(nullptr), &state);
    if (!state.hwnd) return empty;
    window_layer::Register(state.hwnd, window_layer::Kind::Popup, owner);
    Paint(state);
    ForegroundLease foreground;
    foreground.Record(state.hwnd);
    ShowWindow(state.hwnd, SW_SHOWNORMAL);
    foreground.Activate();
    SetCapture(state.hwnd);

    MSG message{};
    bool quit = false;
    while (!state.done && IsWindow(state.owner) && IsWindow(state.hwnd)) {
        const int got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            quit = got == 0;
            break;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (GetCapture() == state.hwnd) ReleaseCapture();
    foreground.Release();
    if (GetForegroundWindow() == state.hwnd && IsWindow(owner)) ForegroundLease::TakeForeground(owner);
    if (state.options.acrylic && state.hwnd) ForgetAcrylicWindow(state.hwnd);
    if (IsWindow(state.hwnd)) DestroyWindow(state.hwnd);
    state.material.Detach();
    if (quit) PostQuitMessage(static_cast<int>(message.wParam));
    return state.result;
}

}  // namespace

IceGlassMenu::Result IceGlassMenu::Show(HWND owner, POINT point, const Options& options,
                                          std::vector<Item> items) {
    return ShowInternal(owner, point, options, std::move(items), false);
}

}  // namespace lume::platform::windows
