#include "apps/settings-shell/widgets/desktop_widget_catalog_page.h"

#include <algorithm>
#include <array>

namespace lume::remake {
namespace {
using Widget = DesktopWidgetComponent;
struct Entry {
    Widget component;
    labels::Text description;
    std::uint32_t color;
};

constexpr std::array<Entry, 12> Entries{{
    {Widget::Time, {L"显示时间和日期", L"顯示時間和日期", L"Show the time and date"}, 0x34343B},
    {Widget::Calendar, {L"查看月历和今天的日期", L"查看月曆和今天的日期", L"View the month at a glance"}, 0xEF5350},
    {Widget::Weather, {L"查看当前天气和预报", L"查看目前天氣和預報", L"See local weather and forecasts"}, 0x359AE6},
    {Widget::TodayTodo, {L"添加和勾选今日待办", L"新增和勾選今日待辦", L"Track today’s tasks"}, 0x5477D7},
    {Widget::Almanac, {L"查看农历和每日宜忌", L"查看農曆和每日宜忌", L"View lunar dates and daily advice"}, 0xD77842},
    {Widget::Performance, {L"查看 CPU、显卡和内存用量", L"查看 CPU、GPU 與記憶體", L"Check CPU, GPU and memory usage"}, 0x2BA67C},
    {Widget::Music, {L"控制正在播放的音乐", L"控制正在播放的音樂", L"Control media playback"}, 0xEC476B},
    {Widget::Spectrum, {L"跟随声音显示动态频谱", L"跟隨聲音顯示動態頻譜", L"Visualize system audio"}, 0x8A5AC8},
    {Widget::Pomodoro, {L"交替安排专注和休息时间", L"交替安排專注和休息時間", L"Alternate focus sessions and breaks"}, 0xF06941},
    {Widget::Moments, {L"轮播照片和视频", L"輪播照片和影片", L"Play photos and videos"}, 0x229B99},
    {Widget::Countdown, {L"记录重要日子的倒数或正数天数", L"記錄重要日子的倒數或正數天數", L"Count days to or since an event"}, 0x5F75D6},
    {Widget::Organizer, {L"整理快捷方式、文件和文件夹", L"整理捷徑、檔案和資料夾", L"Group files, folders and shortcuts"}, 0x358DD8},
}};
constexpr int Count = static_cast<int>(Entries.size());
constexpr float Toolbar = 52.f, Top = 64.5f, Gap = 10.f, Height = 90.f;

struct Grid {
    explicit Grid(PageBounds b) : bounds(b) {
        const float width = b.right - b.left;
        columns = width >= 858 ? 4 : width >= 641 ? 3 : width >= 424 ? 2 : 1;
        cardWidth = (width + Gap) / columns - Gap;
    }
    D2D1_RECT_F Card(int i) const {
        const float x = bounds.left + (i % columns) * (cardWidth + Gap);
        const float y = Top + (i / columns) * (Height + Gap);
        return D2D1::RectF(x, y, x + cardWidth, y + Height);
    }
    int At(float x, float y) const {
        if (y < Toolbar || y >= bounds.height) return -1;
        y += bounds.scroll;
        for (int i = 0; i < Count; ++i) {
            const auto r = Card(i);
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return i;
        }
        return -1;
    }
    PageBounds bounds;
    int columns;
    float cardWidth;
};

// Use the page's existing Direct2D brush and DIP grid; no icon font or per-card resources.
void DrawIcon(SettingsCanvas& c, const Entry& entry, float x, float y) {
    const auto ink = D2D1::ColorF(0xFFFFFF);
    const auto color = D2D1::ColorF(entry.color);
    c.FillRoundRect(x - 12, y - 12, x + 12, y + 12, 6, color);
    const auto line = [&](float x1, float y1, float x2, float y2, float stroke = 1.5f) {
        c.SetBrush(ink);
        c.target->DrawLine({x + x1, y + y1}, {x + x2, y + y2}, c.brush.Get(), stroke);
    };
    switch (entry.component) {
    case Widget::Time:
        c.SetBrush(ink);
        c.target->DrawEllipse(D2D1::Ellipse({x,y}, 7, 7), c.brush.Get(), 1.45f);
        line(0, -5, 0, 0); line(-.4f, -.3f, 3.5f, 2);
        break;
    case Widget::Calendar:
        c.DrawRoundRect(x-7, y-5.5f, x+7, y+7, 2, ink, 1.4f);
        line(-7,-2,7,-2); line(-3.5f,-7,-3.5f,-4); line(3.5f,-7,3.5f,-4);
        for (float dx : {-3.5f, 0.f, 3.5f})
            for (float dy : {1.f, 4.f}) c.FillEllipse(x+dx, y+dy, .9f, .9f, ink);
        break;
    case Widget::Weather:
        c.FillEllipse(x+3.5f, y-3, 4.5f, 4.5f, D2D1::ColorF(0xFFDA54));
        c.FillEllipse(x-1, y+.5f, 4.5f, 4.5f, ink);
        c.FillRoundRect(x-8, y-.5f, x+7.5f, y+6, 3.25f, ink);
        break;
    case Widget::TodayTodo:
        for (float dy : {-4.f, 1.f, 6.f}) {
            line(-7,dy-1,-5.5f,dy+.5f); line(-6,dy+.5f,-3,dy-2.5f); line(-1,dy-1,7,dy-1);
        }
        break;
    case Widget::Almanac:
        c.FillEllipse(x-1, y+.5f, 7, 7, ink);
        c.FillEllipse(x+2, y-2.5f, 6, 6, color);
        line(4,-7,4,-1,1.2f); line(1,-4,7,-4,1.2f);
        break;
    case Widget::Performance:
        line(-8,1,-4,1); line(-4.5f,1.5f,-1.5f,-6); line(-1.5f,-6,1.5f,6);
        line(1.5f,6,4.5f,-1.5f); line(4,-1,8,-1);
        break;
    case Widget::Music:
        line(-3,5,-3,-5); line(-3.5f,-4.5f,6.5f,-6.5f,2.5f); line(6,-7,6,3);
        c.FillEllipse(x-5,y+5,2.8f,2.1f,ink); c.FillEllipse(x+4,y+3,2.8f,2.1f,ink);
        break;
    case Widget::Spectrum: {
        float dx = -7;
        for (float h : {2.5f,5.f,7.5f,4.f,6.f}) {
            c.FillRoundRect(x+dx-1,y-h,x+dx+1,y+h,1,ink);
            dx += 3.5f;
        }
        break;
    }
    case Widget::Pomodoro:
        c.SetBrush(ink);
        c.target->DrawEllipse(D2D1::Ellipse({x,y+1.5f}, 6, 6), c.brush.Get(), 1.5f);
        line(-2.5f,-7,2.5f,-7); line(0,-7,0,-4.5f); line(0,2,3,-1); line(5,-3,6.5f,-4.5f);
        break;
    case Widget::Moments:
        c.DrawRoundRect(x-7, y-6, x+7, y+6, 2, ink, 1.4f);
        c.FillEllipse(x-3.5f,y-2.5f,1.5f,1.5f,ink);
        line(-7,4,-3,1); line(-3.5f,1,-1,3); line(-1.5f,3,3,-2); line(2.5f,-2,7,2);
        break;
    case Widget::Countdown:
        line(-6,-7,6,-7); line(-6,7,6,7);
        for (float side : {-5.f,5.f}) {
            line(side,-7,side,-4); line(side,-4.5f,-side,4.5f); line(side,4,side,7);
        }
        line(-3,-4,3,-4); line(-3,5,3,5);
        break;
    case Widget::Organizer:
        c.FillRoundRect(x-8,y-6,x-.5f,y+1,2,ink);
        c.FillRoundRect(x-8,y-4,x+8,y+6,2,ink);
        c.FillRect(x-8,y-2,x+8,y-1,color);
        break;
    }
}
} // namespace

D2D1_RECT_F DesktopWidgetCatalogPage::GuideTarget(PageBounds bounds, GuideAnchor a) const {
    auto r = Grid(bounds).Card(static_cast<int>(a.row));
    r.top -= bounds.scroll;
    r.bottom -= bounds.scroll;
    return r;
}

float DesktopWidgetCatalogPage::Bottom(PageBounds bounds) const {
    return Grid(bounds).Card(Count - 1).bottom;
}

void DesktopWidgetCatalogPage::Paint(SettingsCanvas& c, PageBounds bounds, bool focused) {
    const Palette palette;
    const Grid grid(bounds);
    for (int i = 0; i < Count; ++i) {
        const auto r = grid.Card(i);
        if (r.bottom <= bounds.scroll + Toolbar || r.top >= bounds.height + bounds.scroll) continue;
        const auto& entry = Entries[i];
        c.FillRoundRect(r.left, r.top, r.right, r.bottom, 11, palette.card);
        DrawIcon(c, entry, r.left + 24, r.top + 24);
        c.Text(WidgetTitle(entry.component).For(language_), c.semibold.Get(),
            r.left + 44, r.top + 10, r.right - 30, r.top + 38, palette.text);
        c.Disclosure(r.right, r.top + 24);
        c.Text(entry.description.For(language_), c.note.Get(),
            r.left + 12, r.top + 47, r.right - 62, r.bottom - 4, palette.secondary);
        c.Toggle(r.right - 2, r.bottom - 23, enabled_(entry.component), false,
            static_cast<std::uint64_t>(entry.component) + 1);
        if (focused && focused_ == i) {
            if (switchFocus_) c.DrawRoundRect(r.right - 55, r.bottom - 37, r.right - 9,
                r.bottom - 9, 14, palette.selected, 1.5f);
            else c.DrawRoundRect(r.left + 1, r.top + 1, r.right - 1, r.bottom - 1, 10, palette.selected, 1.5f);
        }
    }
}

bool DesktopWidgetCatalogPage::Hit(PageBounds bounds, float x, float y) const {
    return Grid(bounds).At(x, y) >= 0;
}

bool DesktopWidgetCatalogPage::Activate(int index, bool toggle) {
    if (index < 0 || index >= Count) return false;
    const auto component = Entries[index].component;
    if (toggle) SetError(!toggle_(component, !enabled_(component)));
    else {
        SetError(false);
        open_(component);
    }
    return true;
}

bool DesktopWidgetCatalogPage::Click(HWND, PageBounds bounds, float x, float y) {
    const Grid grid(bounds);
    const int index = grid.At(x, y);
    if (index < 0) return false;
    const auto r = grid.Card(index);
    focused_ = -1;
    switchFocus_ = false;
    const bool toggle = x >= r.right - 58 && x <= r.right - 6 &&
        y + bounds.scroll >= r.bottom - 40 && y + bounds.scroll <= r.bottom - 6;
    return Activate(index, toggle);
}

bool DesktopWidgetCatalogPage::Key(HWND, PageBounds bounds, WPARAM key, float& scroll) {
    const Grid grid(bounds);
    if (key == VK_ESCAPE) {
        focused_ = -1;
        switchFocus_ = false;
        return true;
    }
    if (key == VK_RETURN || key == VK_SPACE) return Activate(focused_, switchFocus_ || key == VK_SPACE);
    if (key == VK_TAB) {
        const bool reverse = GetKeyState(VK_SHIFT) < 0;
        const int current = focused_ < 0 ? (reverse ? 0 : -1) : 2 * focused_ + (switchFocus_ ? 1 : 0);
        const int next = (current + (reverse ? -1 : 1) + 2 * Count) % (2 * Count);
        focused_ = next / 2;
        switchFocus_ = (next % 2) != 0;
    } else {
        switch (key) {
        case VK_HOME: focused_ = 0; break;
        case VK_END: focused_ = Count - 1; break;
        case VK_LEFT: focused_ = std::max(0, focused_ - 1); break;
        case VK_RIGHT: focused_ = std::min(Count - 1, focused_ + 1); break;
        case VK_UP: focused_ = focused_ < 0 ? Count - 1 : std::max(0, focused_ - grid.columns); break;
        case VK_DOWN: focused_ = focused_ < 0 ? 0 : std::min(Count - 1, focused_ + grid.columns); break;
        default: return false;
        }
        switchFocus_ = false;
    }
    const auto card = grid.Card(focused_);
    if (key == VK_HOME) scroll = 0.f;
    else if (card.top < scroll + Toolbar) scroll = std::max(0.f, card.top - Toolbar - 8);
    else if (card.bottom > scroll + bounds.height - 12) scroll = card.bottom - bounds.height + 12;
    return true;
}

} // namespace lume::remake
