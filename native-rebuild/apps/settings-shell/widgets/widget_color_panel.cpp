#include "apps/settings-shell/widgets/widget_color_panel.h"
#include "apps/settings-shell/settings_text.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cwchar>
#include <cwctype>

namespace lume::remake {
namespace {
using D2D1::ColorF;
using Picker = LumeWidgetColorPicker;
constexpr float Left = 37, Side = 242, Right = Left + Side, FieldTop = 63, PaletteTop = 412;
constexpr unsigned Colors[] = {
    0x57baff, 0x8bf6e3, 0x93f750, 0xffed72, 0xff9c8e, 0xff97ca,
    0x009aff, 0x0edecb, 0x62d933, 0xffc500, 0xff6953, 0xff4799,
    0x0079c9, 0x00a990, 0x1eb71c, 0xff9d00, 0xf1260d, 0xd6146c,
    0x00487b, 0x006963, 0x007300, 0xf57800, 0xb7000e, 0x930d47,
    0xffffff, 0xd5d5d7, 0x939295, 0x5e5d60, 0x2c2c2e, 0x000000
};
constexpr float Cell = Side / 6;
unsigned RGBValue(LumeWidgetColor c) { return (c.red << 16) | (c.green << 8) | c.blue; }

bool CopyCode(HWND owner, const std::wstring& code) {
    const auto size = (code.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) return false;
    void* data = GlobalLock(memory);
    if (!data) { GlobalFree(memory); return false; }
    std::memcpy(data, code.c_str(), size);
    GlobalUnlock(memory);
    bool ok = false;
    if (OpenClipboard(owner)) {
        ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
        CloseClipboard();
    }
    if (!ok) GlobalFree(memory);
    return ok;
}

bool Gradient(SettingsCanvas& canvas, D2D1_RECT_F rect, const D2D1_GRADIENT_STOP* stops, UINT count,
              bool vertical = false, float radius = 0) {
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> colors;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> brush;
    auto* target = canvas.target.Get();
    if (FAILED(target->CreateGradientStopCollection(stops, count, &colors))) return false;
    const auto end = vertical ? D2D1::Point2F(rect.left, rect.bottom) : D2D1::Point2F(rect.right, rect.top);
    if (FAILED(target->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(
            {rect.left, rect.top}, end), colors.Get(), &brush))) return false;
    if (radius) target->FillRoundedRectangle({rect, radius, radius}, brush.Get());
    else target->FillRectangle(rect, brush.Get());
    return true;
}
}

WidgetColorPanel::WidgetColorPanel(LumeWidgetColor initial, COLORREF defaults)
    : defaults_{GetRValue(defaults), GetGValue(defaults), GetBValue(defaults), 255} {
    Set(initial);
}
void WidgetColorPanel::Set(LumeWidgetColor color) {
    color_ = color;
    Picker::ToHSB(color, hue_, saturation_, brightness_);
    const auto* match = std::find(std::begin(Colors), std::end(Colors), RGBValue(color));
    if (match != std::end(Colors)) selected_ = int(match - Colors);
    copied_ = false;
    dirty_ = true;
}
void WidgetColorPanel::Update() {
    color_ = Picker::FromHSB(hue_, saturation_, brightness_, color_.alpha);
    copied_ = false;
    dirty_ = true;
}
void WidgetColorPanel::Select(int i) {
    const auto c = Colors[i];
    Set({BYTE(c >> 16), BYTE(c >> 8), BYTE(c), color_.alpha});
}
std::wstring WidgetColorPanel::Code() const {
    wchar_t hex[8]{};
    swprintf_s(hex, L"%06X", RGBValue(color_));
    return hex;
}
void WidgetColorPanel::BeginEdit() {
    editing_ = true;
    copied_ = false;
    input_ = Code();
    anchor_ = 0;
    caret_ = 6;
}

bool WidgetColorPanel::ConfirmEdit() {
    if (!editing_) return true;
    if (input_.size() != 6) return false;
    const auto value = std::wcstoul(input_.c_str(), nullptr, 16);
    Set({BYTE(value >> 16), BYTE(value >> 8), BYTE(value), color_.alpha});
    editing_ = false;
    focus_ = None;
    return true;
}

void WidgetColorPanel::Insert(std::wstring text) {
    if (!text.empty() && text.front() == L'#') text.erase(0, 1);
    const int start = std::min(anchor_, caret_), length = std::abs(anchor_ - caret_);
    if (input_.size() - length + text.size() > 6) return;
    for (auto& ch : text) {
        if (!std::iswxdigit(ch)) return;
        ch = static_cast<wchar_t>(std::towupper(ch));
    }
    input_.replace(start, length, text);
    anchor_ = caret_ = start + int(text.size());
}

void WidgetColorPanel::Type(HWND hwnd, WPARAM key) {
    const int size = int(input_.size());
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (GetKeyState(VK_CONTROL) < 0) {
        if (key == 'A') { anchor_ = 0; caret_ = size; }
        if (key == 'C' && caret_ != anchor_)
            CopyCode(hwnd, input_.substr(std::min(anchor_, caret_), std::abs(caret_ - anchor_)));
        if (key == 'V' && OpenClipboard(hwnd)) {
            const auto memory = GetClipboardData(CF_UNICODETEXT);
            if (const auto* data = static_cast<const wchar_t*>(GlobalLock(memory))) {
                const auto length = std::min<size_t>(8, GlobalSize(memory) / sizeof(wchar_t));
                if (length && *data) Insert(std::wstring(data, wcsnlen_s(data, length)));
                GlobalUnlock(memory);
            }
            CloseClipboard();
        }
    } else if (key == VK_HOME || key == VK_END || key == VK_LEFT || key == VK_RIGHT) {
        if (key == VK_HOME || key == VK_END) caret_ = key == VK_HOME ? 0 : size;
        else if (!shift && caret_ != anchor_)
            caret_ = key == VK_LEFT ? std::min(caret_,anchor_) : std::max(caret_,anchor_);
        else caret_ = std::clamp(caret_ + (key == VK_LEFT ? -1 : 1), 0, size);
        if (!shift) anchor_ = caret_;
    } else if (key == VK_BACK || key == VK_DELETE) {
        if (caret_ == anchor_) anchor_ = std::clamp(caret_ + (key == VK_BACK ? -1 : 1), 0, size);
        Insert({});
    } else {
        if (shift && key == '3') return; // Optional leading # on a US layout.
        if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) key = '0' + key - VK_NUMPAD0;
        if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'F')) Insert(std::wstring(1, wchar_t(key)));
    }
}

WidgetColorPanel::Part WidgetColorPanel::Hit(float x, float y) const {
    if (x < Left - 5 || x > Right + 5) return None;
    if (y >= 29 && y < 59) return x > 255 ? Close : x > 184 ? Reset : None;
    if (y >= FieldTop && y <= FieldTop + Side) return Field;
    if (y >= 314 && y < 344) return Hue;
    if (y >= 344 && y < 372) return Alpha;
    if (y >= 375 && y < 402 && x < 101) return Format;
    if (y >= PaletteTop && y < PaletteTop + 100 && x >= Left && x < Right) return Swatches;
    if (y >= 528 && y <= 562) {
        if (editing_ && x >= 139 && x < 169) return Confirm;
        return x >= 211 ? Done : x >= 169 ? Copy : x >= 72 ? Hex : None;
    }
    return None;
}

void WidgetColorPanel::Drag(float x, float y) {
    if (down_ == Field) {
        saturation_ = std::clamp((x-Left)/Side, 0.f, 1.f);
        brightness_ = 1 - std::clamp((y-FieldTop)/Side, 0.f, 1.f);
    } else {
        const auto value = std::clamp((x-Left-8)/(Side-16), 0.f, 1.f);
        if (down_ == Hue) hue_ = value;
        if (down_ == Alpha) color_.alpha = BYTE(std::lround(255 * value));
    }
    Update();
}
std::optional<bool> WidgetColorPanel::Activate(HWND hwnd, Part part) {
    if (part == Close) return false;
    if (part == Confirm) ConfirmEdit();
    if (part == Done) return true;
    if (part == Reset) Set(defaults_);
    if (part == Format) rgb_ = !rgb_;
    if (part == Copy) copied_ = CopyCode(hwnd, L"#" + Code());
    if (part == Swatches) Select(selected_);
    return {};
}
std::optional<bool> WidgetColorPanel::Mouse(HWND hwnd, UINT message, float x, float y) {
    const auto part = Hit(x, y);
    if (hover_ != part) { hover_ = part; dirty_ = true; }
    if (message == WM_LBUTTONDOWN) {
        if (part == Hex) {
            pressX_ = x;
            if (!editing_) BeginEdit();
            else anchor_ = caret_ = std::clamp(int(std::lround((x-79)/9)), 0, int(input_.size()));
        } else if (part == Close || part == Reset || part == Field || part == Hue || part == Swatches) {
            editing_ = false;
        } else if (part != Confirm && !ConfirmEdit()) return {};
        down_ = part;
        focus_ = part == Confirm ? Hex : part;
        dirty_ = true;
    }
    if (down_ == Hex && message == WM_MOUSEMOVE && std::abs(x-pressX_) > 2) {
        anchor_ = std::clamp(int(std::lround((pressX_-79)/9)), 0, int(input_.size()));
        caret_ = std::clamp(int(std::lround((x-79)/9)), 0, int(input_.size()));
        dirty_ = true;
    }
    if (down_ == Field || down_ == Alpha || down_ == Hue) Drag(x, y);
    if (message == WM_LBUTTONUP) {
        const auto old = std::exchange(down_, None);
        dirty_ = true;
        if (part == Swatches && old == part)
            selected_ = int((y - PaletteTop) / 20) * 6 + std::clamp(int((x-Left)/Cell), 0, 5);
        if (old == part) return Activate(hwnd, part);
    }
    return {};
}

std::optional<bool> WidgetColorPanel::Key(HWND hwnd, WPARAM key) {
    if (key == VK_ESCAPE) return false;
    dirty_ = true;
    if (editing_ && key != VK_TAB) {
        if (key == VK_RETURN) ConfirmEdit();
        else Type(hwnd, key);
        return {};
    }
    if (key == VK_TAB) {
        const int step = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
        const int current = focus_ == None ? (step > 0 ? -1 : 0) : int(focus_);
        if (!ConfirmEdit()) return {};
        focus_ = Part((current + step + Count) % Count);
        if (focus_ == Hex) BeginEdit();
    } else if (key == VK_RETURN) {
        if (focus_ == Reset || focus_ == Format || focus_ == Copy) return Activate(hwnd, focus_);
        return focus_ != Close;
    } else if (key == VK_SPACE) {
        return Activate(hwnd, focus_);
    } else if (GetKeyState(VK_CONTROL) < 0 && key == 'C') {
        return Activate(hwnd, Copy);
    } else if (key == VK_LEFT || key == VK_RIGHT || key == VK_UP || key == VK_DOWN) {
        const int dx = key == VK_LEFT ? -1 : key == VK_RIGHT ? 1 : 0;
        const int dy = key == VK_UP ? -1 : key == VK_DOWN ? 1 : 0;
        const int step = dx - dy;
        if (focus_ == Swatches) {
            Select(std::clamp(selected_ + 6 * dy + dx, 0, int(std::size(Colors))-1));
        } else {
            if (focus_ == Hue) hue_ = std::clamp(hue_ + step / 360., 0., 1.);
            else if (focus_ == Alpha) color_.alpha = BYTE(std::clamp(color_.alpha + step, 0, 255));
            else if (focus_ == Field) {
                saturation_ = std::clamp(saturation_ + dx * .01, 0., 1.);
                brightness_ = std::clamp(brightness_ - dy * .01, 0., 1.);
            }
            Update();
        }
    }
    return {};
}

bool WidgetColorPanel::Draw(SettingsCanvas& c, std::string_view language) {
    const auto ink = ColorF(0x272333), white = ColorF(0xffffff), accent = ColorF(0x1379ef);
    const auto value = RGBValue(color_);
    auto text = [&](const std::wstring& s, float x, float w, float y, D2D1_COLOR_F color) {
        c.Text(s.c_str(), c.centered.Get(), x, y-13, x+w, y+13, color);
    };
    auto hot = [&](Part part, float x, float y, float width) {
        if (focus_ == part || hover_ == part)
            c.FillRoundRect(x, y-13, x+width, y+13, 6, ColorF(0x201526, down_ == part ? .15f : .075f));
    };
    auto line = [&](float x, float y, float x2, float y2) {
        c.SetBrush(ink);
        c.target->DrawLine({x,y}, {x2,y2}, c.brush.Get(), 1.6f);
    };
    c.Text(labels::Text{L"基础色",L"基礎色",L"Base color"}.For(language), c.semibold.Get(),
        Left+1, 30, 176, 58, ink);
    hot(Reset, 187, 44, 66);
    text(labels::ResetGroup.For(language), 187, 66, 44, ink);
    hot(Close, 256, 44, 26);
    line(264,39,274,49); line(264,49,274,39);

    const auto primary = RGBValue(Picker::FromHSB(hue_, 1, 1, 255));
    const D2D1_GRADIENT_STOP saturation[]{{0,white}, {1,ColorF(primary)}};
    const D2D1_GRADIENT_STOP dark[]{{0,ColorF(0u,0.f)}, {1,ColorF(0u)}};
    const D2D1_RECT_F field{Left, FieldTop, Right, FieldTop+Side};
    if (!Gradient(c, field, saturation, 2) || !Gradient(c, field, dark, 2, true)) return false;
    auto marker = [&](Part part, float x, float y, float r) {
        c.SetBrush(ColorF(0x000000u, .25f));
        c.target->DrawEllipse({{x,y+.6f}, r,r}, c.brush.Get(), 3.2f);
        c.SetBrush(white);
        c.target->DrawEllipse({{x,y}, r,r}, c.brush.Get(), 2);
        if (focus_ == part && down_ != part) {
            c.SetBrush(accent);
            c.target->DrawEllipse({{x,y},r+2,r+2},c.brush.Get(),1);
        }
    };
    marker(Field, Left + float(saturation_)*Side, FieldTop + float(1-brightness_)*Side, 8.5f);
    D2D1_GRADIENT_STOP rainbow[7];
    for (int i = 0; i < 7; ++i)
        rainbow[i] = {(8 + i*(Side-16)/6) / Side, ColorF(RGBValue(Picker::FromHSB(i/6.,1,1,255)))};
    if (!Gradient(c, {Left,319,Right,337}, rainbow, 7, false, 9)) return false;
    marker(Hue, Left + 8 + float(hue_)*(Side-16), 328, 8);

    const auto checker = [&](float x, float y, float w, float h, float radius) {
        c.FillRoundRect(x,y,x+w,y+h,radius,white);
        for (int row = 0; row < 4; ++row) {
            const float edge = row == 0 || row == 3 ? radius*.72f : 1.f;
            for (float j = (row % 2)*5.f; j < w - edge; j += 10)
                c.FillRect(x+std::max(edge,j),y+h*row/4,x+std::min(w-edge,j+5),y+h*(row+1)/4,ColorF(0xc5bdcb));
        }
    };
    checker(Left,349,Side,18,9);
    const D2D1_GRADIENT_STOP fade[]{{8/Side,ColorF(value,0.f)},{1-8/Side,ColorF(value)}};
    if (!Gradient(c, {Left,349,Right,367}, fade, 2, false, 9)) return false;
    marker(Alpha, Left + 8 + (Side-16)*color_.alpha/255, 358, 8);

    hot(Format, Left,388,61);
    text(rgb_ ? L"RGB" : L"HSB", Left, 40, 388, ink);
    line(80,386,84,390); line(84,390,88,386);
    const auto number = [](double n) { return std::to_wstring(std::lround(n)); };
    text(rgb_ ? number(color_.red) : number(hue_*360)+L"°", 98, 42, 388, ink);
    text(rgb_ ? number(color_.green) : number(100*saturation_), 140, 43, 388, ink);
    text(rgb_ ? number(color_.blue) : number(100*brightness_), 183, 43, 388, ink);
    text(number(color_.alpha*100./255)+L"%", 226, 53, 388, ink);
    for (int i=0; i<int(std::size(Colors)); ++i) {
        const float x = Left + (i%6)*Cell, y = PaletteTop + (i/6)*20;
        c.FillRect(x,y,x+Cell,y+20,ColorF(Colors[i]));
        if (value == Colors[i] || (focus_ == Swatches && i == selected_))
            marker(Swatches, x+Cell*.5f, y+10, 5);
    }
    c.FillRect(Left,522,Right,523,ColorF(0x21152c,.1f));
    checker(Left,530,30,30,6);
    c.FillRoundRect(Left,530,Left+30,560,6,ColorF(value, color_.alpha/255.f));
    c.DrawRoundRect(Left,530,Left+30,560,6,ColorF(0x181024,.13f));
    const bool incomplete = editing_ && input_.size() != 6;
    if (editing_) {
        c.FillRoundRect(73,530,167,560,6,ColorF(0xffffff,.18f));
        c.DrawRoundRect(73,530,167,560,6,accent,1.4f);
        const auto start = 79.f + 9 * std::min(anchor_, caret_);
        const auto end = 79.f + 9 * std::max(anchor_, caret_);
        if (start != end) c.FillRect(start,535,end,555,ColorF(0xc3dfff));
        else c.FillRect(start,536,start+1,554,ink);
        for (size_t i=0; i<input_.size(); ++i)
            text(input_.substr(i,1),79.f+9*static_cast<float>(i),9,545,ink);
        hot(Confirm, 139,545,26);
        c.SetBrush(incomplete ? ColorF(0x272333,.28f) : ink);
        c.target->DrawLine({146,545},{151,550},c.brush.Get(),1.7f);
        c.target->DrawLine({150.5f,550},{159,539},c.brush.Get(),1.7f);
    } else {
        hot(Hex,72,545,94);
        text(L"#" + Code(),72,94,545,ink);
    }
    hot(Copy, 169,545,30);
    if (copied_) { line(176,545,181,550); line(181,550,190,540); }
    else {
        c.DrawRoundRect(180,542,190,553,2,ink,1.4f);
        line(184,539,176,539); line(176,538.4f,176,548); line(176,548,178,548);
    }
    c.FillRoundRect(211,530,Right,560,8, ColorF(0x0978f8, incomplete ? .45f : hover_ == Done ? .83f : 1.f));
    if (focus_ == Done) c.DrawRoundRect(209,528,Right+2,562,10,accent);
    text(labels::Text{L"完成",L"完成",L"Done"}.For(language),211,68,545,white);
    return true;
}
}
