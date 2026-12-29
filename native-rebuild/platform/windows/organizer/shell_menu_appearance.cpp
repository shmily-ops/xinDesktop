#include "platform/windows/organizer/shell_menu_appearance.h"
#include "platform/windows/organizer/shell_menu_content.h"
#include <dwmapi.h>
#include <oleacc.h>
#include <algorithm>
#include <cwctype>
#include <list>
#include <string>
#include <vector>

namespace lume::platform::windows {
namespace {
constexpr COLORREF WarningRed = RGB(255, 105, 97);

bool HighContrast() {
    HIGHCONTRASTW contrast{sizeof(contrast)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}
UINT PointDpi(HWND owner, POINT point) {
    UINT dpi = GetDpiForWindow(owner);
    if (const auto library = LoadLibraryW(L"shcore.dll")) {
        using GetMonitorDpi = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        const auto get = reinterpret_cast<GetMonitorDpi>(GetProcAddress(library, "GetDpiForMonitor"));
        UINT x = 0, y = 0;
        if (get && SUCCEEDED(get(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), 0, &x, &y)) && x) dpi = x;
        FreeLibrary(library);
    }
    return dpi ? dpi : 96;
}
std::wstring MenuText(HMENU menu, UINT position) {
    MENUITEMINFOW info{sizeof(info)};
    info.fMask = MIIM_STRING;
    if (!GetMenuItemInfoW(menu, position, TRUE, &info) || !info.cch || info.cch > 32767) return {};
    std::wstring text(static_cast<std::size_t>(info.cch) + 1, L'\0');
    info.dwTypeData = text.data();
    info.cch = static_cast<UINT>(text.size());
    if (!GetMenuItemInfoW(menu, position, TRUE, &info)) return {};
    text.resize(info.cch);
    return text;
}
std::wstring AccessibleText(ULONG_PTR data) {
    if (data < 65536) return {};
    MSAAMENUINFO accessible{};
    SIZE_T copied = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(data),
            &accessible, sizeof(accessible), &copied) || copied != sizeof(accessible) ||
        accessible.dwMSAASignature != MSAA_MENU_SIG || !accessible.pszWText ||
        !accessible.cchWText || accessible.cchWText > 4096) return {};
    std::wstring text(accessible.cchWText, L'\0');
    if (!ReadProcessMemory(GetCurrentProcess(), accessible.pszWText, text.data(),
            text.size() * sizeof(wchar_t), &copied) || copied != text.size() * sizeof(wchar_t)) return {};
    while (!text.empty() && !text.back()) text.pop_back();
    if (text.empty() || std::any_of(text.begin(), text.end(),
        [](wchar_t character) { return character < L' ' && character != L'\t'; })) return {};
    return text;
}
void Fill(HDC dc, const RECT& bounds, COLORREF color) {
    const auto brush = CreateSolidBrush(color);
    FillRect(dc, &bounds, brush);
    DeleteObject(brush);
}
}

struct ShellMenuAppearance::State {
    struct Item {
        // Screen readers can recover text for an owner-drawn standard item.
        MSAAMENUINFO accessible{};
        HMENU menu = nullptr;
        UINT position = 0;
        MENUITEMINFOW original{sizeof(MENUITEMINFOW)};
        std::wstring text;
    };
    struct Menu {
        HMENU handle = nullptr;
        MENUINFO original{sizeof(MENUINFO)};
        HBRUSH material = nullptr;
    };
    HWND owner = nullptr;
    UINT dpi = 96;
    int maximumWidth = 600;
    bool enabled = false;
    bool transparency = true;
    HFONT font = nullptr, boldFont = nullptr;
    HBRUSH background = nullptr;
    HHOOK hook = nullptr;
    MenuStyleOptions style = DefaultMenuStyle;
    MenuStylePalette palette = MenuStylePaletteFor(DefaultMenuStyle);
    UINT accentCommand = 0;
    std::list<Item> items;
    std::vector<Menu> menus;
    std::vector<HWND> windows;
    static thread_local State* active;

    int Px(int value) const { return MulDiv(value, static_cast<int>(dpi), 96); }
    State(HWND window, POINT point, MenuStyleOptions requested, UINT accent)
        : owner(window), dpi(PointDpi(window, point)), style(SanitizeMenuStyle(requested)),
          palette(MenuStylePaletteFor(style)), accentCommand(accent) {
        if (HighContrast()) return;
        DWORD transparent = 1, bytes = sizeof(transparent);
        if (RegGetValueW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &transparent, &bytes) == ERROR_SUCCESS)
            transparency = transparent != 0;
        MONITORINFO monitor{sizeof(monitor)};
        if (GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor))
            maximumWidth = std::max(Px(100), static_cast<int>(monitor.rcWork.right - monitor.rcWork.left) - Px(24));
        LOGFONTW descriptor{};
        descriptor.lfHeight = -Px(13);
        descriptor.lfWeight = FW_NORMAL;
        // Grayscale AA: ClearType's subpixel fringes show up as colour edges
        // on the frosted, translucent background over liquid glass.
        descriptor.lfQuality = ANTIALIASED_QUALITY;
        wcscpy_s(descriptor.lfFaceName, L"Segoe UI");
        font = CreateFontIndirectW(&descriptor);
        descriptor.lfWeight = FW_SEMIBOLD;
        boldFont = CreateFontIndirectW(&descriptor);
        background = CreateSolidBrush(palette.background);
        enabled = font && boldFont && background && !active;
        if (enabled) {
            active = this;
            hook = SetWindowsHookExW(WH_CALLWNDPROC, WindowMessage, nullptr, GetCurrentThreadId());
        }
    }
    ~State() {
        Restore();
        if (hook) UnhookWindowsHookEx(hook);
        if (active == this) active = nullptr;
        if (font) DeleteObject(font);
        if (boldFont) DeleteObject(boldFont);
        if (background) DeleteObject(background);
    }
    static LRESULT CALLBACK WindowMessage(int code, WPARAM wparam, LPARAM lparam) {
        if (code >= 0 && active) {
            const auto& message = *reinterpret_cast<const CWPSTRUCT*>(lparam);
            if (message.message == WM_WINDOWPOSCHANGING) active->CaptureWindow(message);
            if (message.message == WM_WINDOWPOSCHANGED) active->StyleWindow(message.hwnd);
        }
        return CallNextHookEx(nullptr, code, wparam, lparam);
    }
    void StyleWindow(HWND window) {
        if (std::find(windows.begin(), windows.end(), window) != windows.end()) return;
        wchar_t name[32]{};
        if (!GetClassNameW(window, name, _countof(name)) || wcscmp(name, L"#32768")) return;
        windows.push_back(window);
        // DWM attributes are optional. Windows 10 uses the rounded region,
        // and unsupported compositor attributes leave menu behavior intact.
        const DWORD corner = 2;
        const COLORREF border = palette.border;
        DwmSetWindowAttribute(window, static_cast<DWMWINDOWATTRIBUTE>(33), &corner, sizeof(corner));
        DwmSetWindowAttribute(window, static_cast<DWMWINDOWATTRIBUTE>(34), &border, sizeof(border));
        RECT bounds{};
        if (GetWindowRect(window, &bounds)) {
            const auto region = CreateRoundRectRgn(0, 0, bounds.right - bounds.left + 1,
                bounds.bottom - bounds.top + 1, Px(static_cast<int>(style.corner)),
                Px(static_cast<int>(style.corner)));
            if (region && !SetWindowRgn(window, region, FALSE)) DeleteObject(region);
        }
    }
    HBRUSH Frosted(const RECT& bounds) {
        if (!transparency) return nullptr;
        const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return nullptr;
        constexpr int reduction = 4;
        const int smallWidth = std::max(1, (width + reduction - 1) / reduction);
        const int smallHeight = std::max(1, (height + reduction - 1) / reduction);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = smallWidth;
        info.bmiHeader.biHeight = -smallHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* data = nullptr;
        const auto screen = GetDC(nullptr), memory = CreateCompatibleDC(screen);
        const auto bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &data, nullptr, 0);
        if (!screen || !memory || !bitmap || !data) {
            if (bitmap) DeleteObject(bitmap);
            if (memory) DeleteDC(memory);
            if (screen) ReleaseDC(nullptr, screen);
            return nullptr;
        }
        const auto previous = SelectObject(memory, bitmap);
        SetStretchBltMode(memory, HALFTONE);
        const bool copied = StretchBlt(memory, 0, 0, smallWidth, smallHeight, screen,
            bounds.left, bounds.top, width, height, SRCCOPY) != FALSE;
        GdiFlush();
        std::vector<DWORD> blurred(static_cast<std::size_t>(smallWidth) * smallHeight);
        auto* pixels = static_cast<DWORD*>(data);
        if (copied) {
            const int radius = static_cast<int>(MenuStyleBlurRadius(style));
            const int taps = 2 * radius + 1;
            const auto pass = [radius, taps](const DWORD* source, DWORD* target, int lines, int count, int stride, int step) {
                for (int line = 0; line < lines; ++line) {
                    int red = 0, green = 0, blue = 0;
                    const auto add = [&](int index, int weight) {
                        const auto pixel = source[line * stride + std::clamp(index, 0, count - 1) * step];
                        red += int((pixel >> 16) & 255) * weight;
                        green += int((pixel >> 8) & 255) * weight;
                        blue += int(pixel & 255) * weight;
                    };
                    for (int index = -radius; index <= radius; ++index) add(index, 1);
                    for (int index = 0; index < count; ++index) {
                        target[line * stride + index * step] =
                            (DWORD(red / taps) << 16) | (DWORD(green / taps) << 8) | DWORD(blue / taps);
                        add(index - radius, -1);
                        add(index + radius + 1, 1);
                    }
                }
            };
            for (int iteration = 0; iteration < (style.blur ? 2 : 0); ++iteration) {
                pass(pixels, blurred.data(), smallHeight, smallWidth, smallWidth, 1);
                pass(blurred.data(), pixels, smallWidth, smallHeight, 1, smallWidth);
            }
            const unsigned tintRed = GetRValue(palette.background);
            const unsigned tintGreen = GetGValue(palette.background);
            const unsigned tintBlue = GetBValue(palette.background);
            const unsigned base = style.opacity > 5u ? style.opacity - 5u : 0u;
            for (int y = 0; y < smallHeight; ++y) for (int x = 0; x < smallWidth; ++x) {
                const auto pixel = pixels[static_cast<std::size_t>(y) * smallWidth + x];
                const unsigned sheen = 5u * static_cast<unsigned>(smallHeight - y) / smallHeight;
                const unsigned opacity = std::min(100u, base + sheen);
                const unsigned red = (((pixel >> 16) & 255) * (100 - opacity) + tintRed * opacity) / 100;
                const unsigned green = (((pixel >> 8) & 255) * (100 - opacity) + tintGreen * opacity) / 100;
                const unsigned blue = ((pixel & 255) * (100 - opacity) + tintBlue * opacity) / 100;
                pixels[static_cast<std::size_t>(y) * smallWidth + x] = (red << 16) | (green << 8) | blue;
            }
        }
        HBRUSH result = nullptr;
        if (copied) {
            const auto target = CreateCompatibleDC(screen);
            const auto large = CreateCompatibleBitmap(screen, width, height);
            if (target && large) {
                const auto old = SelectObject(target, large);
                SetStretchBltMode(target, HALFTONE);
                if (StretchBlt(target, 0, 0, width, height, memory, 0, 0, smallWidth, smallHeight, SRCCOPY))
                    result = CreatePatternBrush(large);
                SelectObject(target, old);
            }
            if (large) DeleteObject(large);
            if (target) DeleteDC(target);
        }
        SelectObject(memory, previous);
        DeleteObject(bitmap);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return result;
    }
    void CaptureWindow(const CWPSTRUCT& message) {
        const auto* position = reinterpret_cast<const WINDOWPOS*>(message.lParam);
        if (!position || !(position->flags & SWP_SHOWWINDOW)) return;
        wchar_t name[32]{};
        if (!GetClassNameW(message.hwnd, name, _countof(name)) || wcscmp(name, L"#32768")) return;
        const auto popup = reinterpret_cast<HMENU>(SendMessageW(message.hwnd, MN_GETHMENU, 0, 0));
        const auto found = std::find_if(menus.begin(), menus.end(),
            [popup](const Menu& menu) { return menu.handle == popup; });
        if (found == menus.end()) return;
        RECT bounds{};
        if (!GetWindowRect(message.hwnd, &bounds)) return;
        const int x = (position->flags & SWP_NOMOVE) ? bounds.left : position->x;
        const int y = (position->flags & SWP_NOMOVE) ? bounds.top : position->y;
        const int width = (position->flags & SWP_NOSIZE) ? bounds.right - bounds.left : position->cx;
        const int height = (position->flags & SWP_NOSIZE) ? bounds.bottom - bounds.top : position->cy;
        if (found->material) DeleteObject(found->material);
        found->material = Frosted({x, y, x + width, y + height});
        MENUINFO menu{sizeof(menu)};
        menu.fMask = MIM_BACKGROUND;
        menu.hbrBack = found->material ? found->material : background;
        SetMenuInfo(popup, &menu);
    }
    HBRUSH Material(HMENU popup) const {
        const auto found = std::find_if(menus.begin(), menus.end(),
            [popup](const Menu& menu) { return menu.handle == popup; });
        return found != menus.end() && found->material ? found->material : background;
    }
    Item* Find(ULONG_PTR value) {
        for (auto& item : items) if (reinterpret_cast<ULONG_PTR>(&item) == value) return &item;
        return nullptr;
    }
    void RestoreItems(HMENU popup = nullptr) {
        for (auto current = items.begin(); current != items.end();) {
            auto& item = *current;
            if (popup && item.menu != popup) { ++current; continue; }
            if (IsMenu(item.menu)) {
                const auto count = GetMenuItemCount(item.menu);
                for (int index = 0; index < count; ++index) {
                    MENUITEMINFOW live{sizeof(live)};
                    live.fMask = MIIM_DATA;
                    if (!GetMenuItemInfoW(item.menu, static_cast<UINT>(index), TRUE, &live) ||
                        live.dwItemData != reinterpret_cast<ULONG_PTR>(&item)) continue;
                    auto original = item.original;
                    original.fMask = MIIM_FTYPE | MIIM_DATA | MIIM_BITMAP | MIIM_CHECKMARKS;
                    SetMenuItemInfoW(item.menu, static_cast<UINT>(index), TRUE, &original);
                    break;
                }
            }
            current = items.erase(current);
        }
    }
    void Restore() {
        RestoreItems();
        for (const auto& menu : menus) {
            if (IsMenu(menu.handle)) {
                auto original = menu.original;
                original.fMask = MIM_BACKGROUND;
                SetMenuInfo(menu.handle, &original);
            }
            if (menu.material) DeleteObject(menu.material);
        }
        menus.clear();
    }
    void Prepare(HMENU popup) {
        if (!enabled || !IsMenu(popup)) return;
        if (std::none_of(menus.begin(), menus.end(), [popup](const Menu& menu) { return menu.handle == popup; })) {
            Menu menu;
            menu.handle = popup;
            menu.original.fMask = MIM_BACKGROUND;
            if (GetMenuInfo(popup, &menu.original)) menus.push_back(menu);
        }
        MENUINFO menu{sizeof(menu)};
        menu.fMask = MIM_BACKGROUND;
        menu.hbrBack = Material(popup);
        SetMenuInfo(popup, &menu);
        const auto count = GetMenuItemCount(popup);
        for (int index = 0; index < count; ++index) {
            MENUITEMINFOW info{sizeof(info)};
            info.fMask = MIIM_FTYPE | MIIM_DATA | MIIM_ID | MIIM_BITMAP | MIIM_CHECKMARKS | MIIM_SUBMENU;
            if (!GetMenuItemInfoW(popup, static_cast<UINT>(index), TRUE, &info)) continue;
            if (Find(info.dwItemData) ||
                (info.fType & (MFT_MENUBREAK | MFT_MENUBARBREAK | MFT_RIGHTJUSTIFY | MFT_RIGHTORDER))) continue;
            auto text = MenuText(popup, static_cast<UINT>(index));
            if (text.empty() && (info.fType & MFT_OWNERDRAW)) text = AccessibleText(info.dwItemData);
            // An extension without public text retains its own measurement
            // and drawing. Readable items share the menu's typography.
            if (text.empty() && !(info.fType & MFT_SEPARATOR)) continue;
            items.emplace_back();
            auto& item = items.back();
            item.menu = popup;
            item.position = static_cast<UINT>(index);
            item.original = info;
            item.text = std::move(text);
            item.accessible.dwMSAASignature = MSAA_MENU_SIG;
            item.accessible.cchWText = static_cast<DWORD>(item.text.size());
            item.accessible.pszWText = item.text.data();
            info.fMask = MIIM_FTYPE | MIIM_DATA | MIIM_BITMAP | MIIM_CHECKMARKS;
            info.fType |= MFT_OWNERDRAW;
            info.dwItemData = reinterpret_cast<ULONG_PTR>(&item);
            info.hbmpItem = info.hbmpChecked = info.hbmpUnchecked = nullptr;
            if (!SetMenuItemInfoW(popup, static_cast<UINT>(index), TRUE, &info)) items.pop_back();
        }
    }
    void AfterInitialize(HMENU popup) {
        // Changing an already visible ancestor invalidates Windows' cached
        // layout. Only the popup currently being initialized is modified.
        Prepare(popup);
    }
    bool Measure(MEASUREITEMSTRUCT& measure) {
        if (measure.CtlType != ODT_MENU) return false;
        const auto* item = Find(measure.itemData);
        if (!item) return false;
        if (item->original.fType & MFT_SEPARATOR) {
            measure.itemWidth = static_cast<UINT>(Px(80));
            measure.itemHeight = static_cast<UINT>(Px(9));
            return true;
        }
        const auto dc = GetDC(owner);
        const auto previous = SelectObject(dc, boldFont);
        RECT text{};
        DrawTextW(dc, item->text.c_str(), static_cast<int>(item->text.size()), &text,
            DT_CALCRECT | DT_SINGLELINE | DT_EXPANDTABS);
        SelectObject(dc, previous);
        ReleaseDC(owner, dc);
        measure.itemWidth = static_cast<UINT>(std::min(maximumWidth,
            std::max(Px(190), static_cast<int>(text.right - text.left) + Px(61))));
        measure.itemHeight = static_cast<UINT>(Px(28));
        return true;
    }
    bool Draw(DRAWITEMSTRUCT& draw) {
        if (draw.CtlType != ODT_MENU) return false;
        const auto* item = Find(draw.itemData);
        if (!item) return false;
        const auto dc = draw.hDC;
        const auto saved = SaveDC(dc);
        FillRect(dc, &draw.rcItem, Material(item->menu));
        if (item->original.fType & MFT_SEPARATOR) {
            auto bounds = draw.rcItem;
            bounds.left += Px(12);
            bounds.right -= Px(12);
            bounds.top = (bounds.top + bounds.bottom) / 2;
            bounds.bottom = bounds.top + std::max(1, Px(1));
            Fill(dc, bounds, palette.separator);
            RestoreDC(dc, saved);
            return true;
        }
        const bool disabled = (draw.itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
        if ((draw.itemState & ODS_SELECTED) && !disabled) {
            auto bounds = draw.rcItem;
            InflateRect(&bounds, -Px(4), -Px(1));
            const auto brush = CreateSolidBrush(palette.hover);
            const auto previousBrush = SelectObject(dc, brush);
            const auto previousPen = SelectObject(dc, GetStockObject(NULL_PEN));
            const int round = Px(std::max(1, static_cast<int>(style.corner) / 2));
            RoundRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom, round, round);
            SelectObject(dc, previousPen);
            SelectObject(dc, previousBrush);
            DeleteObject(brush);
        }
        const bool accent = style.endTaskAccent != 0 && accentCommand != 0 &&
                            item->original.wID == accentCommand;
        const auto color = disabled ? palette.disabled : accent ? WarningRed : palette.foreground;
        SetTextColor(dc, color);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, (draw.itemState & ODS_DEFAULT) ? boldFont : font);
        auto textBounds = draw.rcItem;
        textBounds.left += Px(37);
        textBounds.right -= Px(24);
        auto flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
        if (draw.itemState & ODS_NOACCEL) flags |= DT_HIDEPREFIX;
        const auto tab = item->text.find(L'\t');
        const auto labelLength = tab == std::wstring::npos ? item->text.size() : tab;
        if (tab != std::wstring::npos) {
            const auto shortcut = item->text.substr(tab + 1);
            RECT shortcutMeasure{};
            DrawTextW(dc, shortcut.c_str(), static_cast<int>(shortcut.size()), &shortcutMeasure,
                DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            auto shortcutBounds = textBounds;
            shortcutBounds.left = std::max(textBounds.left, textBounds.right - shortcutMeasure.right);
            DrawTextW(dc, shortcut.c_str(), static_cast<int>(shortcut.size()), &shortcutBounds,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            textBounds.right = shortcutBounds.left - Px(24);
        }
        DrawTextW(dc, item->text.c_str(), static_cast<int>(labelLength), &textBounds, flags);
        const auto middle = (draw.rcItem.top + draw.rcItem.bottom) / 2;
        if (item->original.wID == ShellMenuAddToDock || item->original.wID == ShellMenuAddToLaunchpad) {
            const auto pen = CreatePen(PS_SOLID, std::max(1, Px(1)), color);
            const auto oldPen = SelectObject(dc, pen);
            const auto oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
            const int x = draw.rcItem.left + Px(20);
            if (item->original.wID == ShellMenuAddToDock) {
                const POINT pin[] = {
                    {x, middle - Px(6)}, {x + Px(6), middle}, {x + Px(4), middle + Px(2)},
                    {x + Px(2), middle}, {x, middle + Px(2)}, {x, middle + Px(4)},
                    {x - Px(4), middle}, {x - Px(2), middle}, {x, middle - Px(2)},
                    {x - Px(2), middle - Px(4)}, {x, middle - Px(6)}};
                Polyline(dc, pin, _countof(pin));
                MoveToEx(dc, x - Px(2), middle + Px(2), nullptr);
                LineTo(dc, x - Px(6), middle + Px(6));
            } else {
                const int left = x - Px(6), top = middle - Px(6);
                const int right = x + Px(6), bottom = middle + Px(6);
                Rectangle(dc, left, top, right + 1, bottom + 1);
                for (int division = -2; division <= 2; division += 4) {
                    MoveToEx(dc, x + Px(division), top, nullptr);
                    LineTo(dc, x + Px(division), bottom);
                    MoveToEx(dc, left, middle + Px(division), nullptr);
                    LineTo(dc, right, middle + Px(division));
                }
            }
            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
        }
        if (draw.itemState & ODS_CHECKED) {
            if (item->original.fType & MFT_RADIOCHECK) {
                const auto brush = CreateSolidBrush(color);
                const auto oldBrush = SelectObject(dc, brush);
                const auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
                const int x = draw.rcItem.left + Px(15);
                Ellipse(dc, x - Px(3), middle - Px(3), x + Px(3), middle + Px(3));
                SelectObject(dc, oldPen);
                SelectObject(dc, oldBrush);
                DeleteObject(brush);
                RestoreDC(dc, saved);
                return true;
            }
            const auto pen = CreatePen(PS_SOLID, std::max(1, Px(2)), color);
            const auto previous = SelectObject(dc, pen);
            const int x = draw.rcItem.left + Px(15);
            MoveToEx(dc, x - Px(5), middle, nullptr);
            LineTo(dc, x - Px(1), middle + Px(4));
            LineTo(dc, x + Px(6), middle - Px(4));
            SelectObject(dc, previous);
            DeleteObject(pen);
        }
        // The native menu window reserves and draws submenu arrows itself.
        RestoreDC(dc, saved);
        return true;
    }
    bool Character(WPARAM wparam, LPARAM lparam, LRESULT& result) {
        const auto popup = reinterpret_cast<HMENU>(lparam);
        const auto expected = std::towupper(static_cast<wchar_t>(LOWORD(wparam)));
        std::vector<UINT> matches;
        UINT highlighted = static_cast<UINT>(-1);
        const auto count = GetMenuItemCount(popup);
        for (int index = 0; index < count; ++index) {
            MENUITEMINFOW info{sizeof(info)};
            info.fMask = MIIM_STATE | MIIM_DATA;
            if (!GetMenuItemInfoW(popup, static_cast<UINT>(index), TRUE, &info)) continue;
            if (info.fState & MFS_HILITE) highlighted = static_cast<UINT>(index);
            if (info.fState & (MFS_DISABLED | MFS_GRAYED)) continue;
            const auto* item = Find(info.dwItemData);
            if (!item) continue;
            for (std::size_t position = 0; position + 1 < item->text.size(); ++position) {
                if (item->text[position] != L'&') continue;
                if (item->text[position + 1] == L'&') { ++position; continue; }
                if (std::towupper(item->text[position + 1]) == expected) matches.push_back(static_cast<UINT>(index));
                break;
            }
        }
        if (matches.empty()) return false;
        auto choice = matches.front();
        if (matches.size() > 1 && highlighted != static_cast<UINT>(-1)) {
            const auto next = std::find_if(matches.begin(), matches.end(), [highlighted](UINT index) { return index > highlighted; });
            if (next != matches.end()) choice = *next;
        }
        const bool submenu = GetSubMenu(popup, static_cast<int>(choice)) != nullptr;
        result = MAKELRESULT(choice, matches.size() == 1 && !submenu ? MNC_EXECUTE : MNC_SELECT);
        return true;
    }
};
thread_local ShellMenuAppearance::State* ShellMenuAppearance::State::active = nullptr;

ShellMenuAppearance::ShellMenuAppearance(HWND owner, POINT point, MenuStyleOptions style, UINT accentCommand)
    : state_(std::make_unique<State>(owner, point, style, accentCommand)) {}
ShellMenuAppearance::~ShellMenuAppearance() = default;
void ShellMenuAppearance::BeforeInitialize(HMENU popup) { state_->RestoreItems(popup); }
void ShellMenuAppearance::AfterInitialize(HMENU popup) { state_->AfterInitialize(popup); }
void ShellMenuAppearance::Restore() { state_->Restore(); }
bool ShellMenuAppearance::HandleMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) {
    if (!state_->enabled) return false;
    if (message == WM_MEASUREITEM && lparam && state_->Measure(*reinterpret_cast<MEASUREITEMSTRUCT*>(lparam))) {
        result = TRUE;
        return true;
    }
    if (message == WM_DRAWITEM && lparam && state_->Draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lparam))) {
        result = TRUE;
        return true;
    }
    return message == WM_MENUCHAR && state_->Character(wparam, lparam, result);
}
}
