#include "apps/settings-shell/island/island_widgets_page.h"
#include "apps/settings-shell/membership_badge.h"
#include "apps/settings-shell/resource.h"
#include "apps/settings-shell/widgets/widget_gallery.h"
#include "apps/shell/widget_style_access.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>
#include <optional>

namespace lume::remake {
namespace {
using labels::Text;
using Widget = dynamic_island::ExpandedWidget;
using platform::windows::IslandClockStyle;
using platform::windows::IslandCalendarStyle;
using platform::windows::IslandMusicStyle;

constexpr Text Compact{L"收缩态", L"收合態", L"Collapsed"};
constexpr Text Expanded{L"展开态", L"展開模式", L"Expanded"};
constexpr Text ExpandedWidgets{L"展开态组件", L"展開模式元件", L"Expanded widgets"};
constexpr Text InIsland{L"岛内", L"島內", L"In island"};
constexpr Text Available{L"未加入", L"未加入", L"Available"};
constexpr Text EmptyIsland{L"还没有添加组件", L"尚未新增元件", L"No components added"};
constexpr Text AllAdded{L"所有组件均已加入", L"所有元件均已新增", L"All components have been added"};
constexpr Text TapOrDrag{L"点击标签加入或移出，拖动排序",
    L"點選標籤加入或移出，拖曳排序",
    L"Click to add or remove. Drag to reorder."};
constexpr Text WidgetStyles{L"组件样式", L"元件樣式", L"Widget styles"};
constexpr Text StyleDoesNotAdd{L"选择样式不会自动加入组件",
    L"選擇樣式不會自動加入元件", L"Choosing a style won’t add the widget."};
constexpr Text SaveFailed{L"保存失败，已恢复原来的组件设置。",
    L"儲存失敗，已還原原本的元件設定。",
    L"Couldn’t save. Previous settings restored."};
constexpr Text CapacityReached{L"最多可加入五个组件",
    L"最多可新增五個元件", L"You can add up to five components."};

constexpr std::array<Text, dynamic_island::ExpandedWidgetIds.size()> WidgetNames{{
    {L"音乐", L"音樂", L"Music"},
    {L"日历", L"日曆", L"Calendar"},
    {L"专注", L"專注", L"Focus"},
    {L"性能", L"效能", L"Performance"},
    {L"待办", L"待辦", L"To-dos"},
    {L"时间", L"時間", L"Clock"},
    {L"倒数日", L"倒數日", L"Countdown"}
}};
struct StyleCard {
    Text name;
    int image = 0, englishImage = 0;
    const WidgetGalleryEntry* desktop = nullptr;
    bool MembersOnly() const {
        return desktop &&
            ((desktop->component == DesktopWidgetComponent::Time && shell::MemberClockStyle(desktop->style)) ||
             (desktop->component == DesktopWidgetComponent::Music && shell::MemberMusicStyle(desktop->style)));
    }
};

void AddDesktopStyle(std::vector<StyleCard>& cards, DesktopWidgetComponent component, int style) {
    const auto& entries = WidgetGalleryEntries();
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& item) {
        return item.component == component && item.style == style;
    });
    if (entry != entries.end()) cards.push_back({entry->name, 0, 0, &*entry});
}

const std::vector<StyleCard>& StylesFor(Widget widget) {
    constexpr Text standard{L"默认样式", L"預設樣式", L"Default"};
    static const auto clock = [] {
        std::vector<StyleCard> styles{
            {{L"简约时间", L"簡約時間", L"Simple"}, IDR_ISLAND_CLOCK_SIMPLE, IDR_ISLAND_CLOCK_SIMPLE_EN},
            {{L"时间进度", L"時間進度", L"Progress"}, IDR_ISLAND_CLOCK_PROGRESS, IDR_ISLAND_CLOCK_PROGRESS_EN},
            {{L"数码时钟", L"數碼時鐘", L"Digital"}, IDR_ISLAND_CLOCK_DIGITAL, IDR_ISLAND_CLOCK_DIGITAL_EN},
            {{L"大字日期", L"大字日期", L"Date"}, IDR_ISLAND_CLOCK_DATE, IDR_ISLAND_CLOCK_DATE_EN},
            {{L"翻页时钟", L"翻頁時鐘", L"Flip"}, IDR_ISLAND_CLOCK_FLIP, IDR_ISLAND_CLOCK_FLIP_EN},
            {{L"像素时钟", L"像素時鐘", L"Pixel"}, IDR_ISLAND_CLOCK_PIXEL, IDR_ISLAND_CLOCK_PIXEL_EN}};
        for (const auto style : platform::windows::IslandDesktopClocks)
            AddDesktopStyle(styles, DesktopWidgetComponent::Time, static_cast<int>(style));
        return styles;
    }();
    static const auto calendar = [standard] {
        std::vector<StyleCard> styles{{standard, IDR_ISLAND_STYLE_CALENDAR, IDR_ISLAND_STYLE_CALENDAR_EN}};
        for (const auto theme : platform::windows::IslandDesktopCalendars)
            AddDesktopStyle(styles, DesktopWidgetComponent::Calendar, static_cast<int>(theme));
        return styles;
    }();
    static const auto music = [standard] {
        std::vector<StyleCard> styles{{standard, IDR_ISLAND_STYLE_MUSIC, IDR_ISLAND_STYLE_MUSIC_EN}};
        for (const int style : {2, 3}) AddDesktopStyle(styles, DesktopWidgetComponent::Music, style);
        return styles;
    }();
    static const std::vector<StyleCard> todos{{standard, IDR_ISLAND_STYLE_TODOS, IDR_ISLAND_STYLE_TODOS_EN}};
    static const auto system = [standard] {
        std::vector<StyleCard> styles;
        AddDesktopStyle(styles, DesktopWidgetComponent::Performance, 2);
        if (!styles.empty()) styles.front().name = standard;
        return styles;
    }();
    switch (widget) {
    case Widget::CalendarWeather: return calendar;
    case Widget::Music: return music;
    case Widget::Todos: return todos;
    case Widget::System: return system;
    default: return clock;
    }
}
constexpr std::uint64_t ExpandedTabMotionId = 0x69736C616E645461ull;
constexpr std::size_t NoDrag = static_cast<std::size_t>(-1);
constexpr float TagLift = 3.f;

std::size_t WidgetIndex(Widget widget) {
    return static_cast<std::size_t>(widget);
}

float CategoryLabelWidth(Widget widget, bool english) {
    const auto& name = WidgetNames[WidgetIndex(widget)];
    return static_cast<float>(std::wcslen(name.For(english ? "en" : "zh-CN"))) * (english ? 6.6f : 13.f);
}

// Sample the last painted frame, including after a synchronous settings save.
void SampleMotion(MotionValue& motion, float& painted, float target, MotionValue::TimePoint now, int ms) {
    if (!ms || !motion.Initialized()) {
        motion.Snap(target);
    } else if (motion.Target() != target) {
        motion.Snap(painted);
        motion.Retarget(target, now, MotionValue::Duration(ms));
    }
    painted = motion.Value(now);
}

void CheckMark(SettingsCanvas& c, float x, float y, float alpha = 1.f) {
    c.SetBrush(D2D1::ColorF(0xFFFFFF, alpha));
    c.target->DrawLine({x - 3.5f, y}, {x - 1.f, y + 2.5f}, c.brush.Get(), 1.55f);
    c.target->DrawLine({x - 1.5f, y + 3.f}, {x + 3.5f, y - 3.f}, c.brush.Get(), 1.55f);
}

void WidgetIcon(SettingsCanvas& c, Widget widget, ID2D1Bitmap* clock, float x, float y) {
    if (widget == Widget::Clock && clock) {
        c.target->DrawBitmap(clock, D2D1::RectF(x - 8, y - 8, x + 8, y + 8));
        return;
    }
    const auto white = Palette{}.white;
    const auto tile = [&](UINT32 color) {
        c.FillRoundRect(x - 8, y - 8, x + 8, y + 8, 4.f, D2D1::ColorF(color));
        c.SetBrush(white);
    };
    const auto stroke = [&](float x1, float y1, float x2, float y2) {
        c.target->DrawLine({x + x1, y + y1}, {x + x2, y + y2}, c.brush.Get(), 1.4f);
    };
    switch (widget) {
    case Widget::Clock:
        tile(0xFF912E);
        c.target->DrawEllipse(D2D1::Ellipse({x, y}, 5.f, 5.f), c.brush.Get(), 1.1f);
        stroke(0, 0, 0, -3); stroke(0, 0, 2, 1);
        break;
    case Widget::Music:
        tile(0xE756AC);
        stroke(-1, 3, -1, -3.5f); stroke(-1.7f, -3.5f, 4, -4.5f);
        stroke(3.5f, -4.5f, 3.5f, 2);
        c.FillEllipse(x - 2.3f, y + 3, 2.f, 1.6f, white);
        c.FillEllipse(x + 2.2f, y + 2, 2.f, 1.6f, white);
        break;
    case Widget::CalendarWeather:
        tile(0x4088F6);
        c.FillRoundRect(x - 5, y - 4, x + 5, y + 5, 1.5f, white);
        c.FillRect(x - 5, y - 2, x + 5, y - 1, D2D1::ColorF(0x4088F6));
        c.FillEllipse(x, y + 2, 1.6f, 1.6f, D2D1::ColorF(0xFFAD32));
        break;
    case Widget::Todos:
        tile(0x21B7AB);
        CheckMark(c, x, y);
        break;
    case Widget::System:
        tile(0x14A39B);
        stroke(-5, 2, -2, -2); stroke(-2, -2, 1, 1); stroke(1, 1, 5, -4);
        break;
    case Widget::Countdown:
        tile(0x54A7EC);
        stroke(-4, -4, 4, -4); stroke(-4, 4, 4, 4);
        stroke(-3, -4, 3, 4); stroke(-3, 4, 3, -4);
        break;
    default: break;
    }
}
}

IslandWidgetsPage::Layout::Layout(PageBounds b, std::size_t selected, std::size_t available, bool isEnglish)
    : selectedCount(selected), availableCount(available), english(isEnglish) {
    center = (b.left + b.right) / 2;
    width = std::min(840.f, b.right - b.left);
    height = std::clamp(width * (216.f / 743.f), 156.f, 244.f);
    bottom = top + height;
    panels = bottom + 15.f;
}

bool IslandWidgetsPage::Layout::Tabs(float x, float y) const {
    return std::abs(x - center) <= tab && y >= bottom - 30 && y <= bottom;
}

D2D1_RECT_F IslandWidgetsPage::Layout::Panel(bool selected) const {
    const auto panelHeight = [](std::size_t count) {
        return 39.f + static_cast<float>(std::max<std::size_t>(1, (count + 2) / 3)) * tagPitch;
    };
    const float y = panels + 31.f + (selected ? 0.f : panelHeight(selectedCount) + 7.f);
    return D2D1::RectF(center - width / 2, y, center + width / 2,
        y + panelHeight(selected ? selectedCount : availableCount));
}

D2D1_RECT_F IslandWidgetsPage::Layout::Tag(bool selected, std::size_t index) const {
    const auto panel = Panel(selected);
    const float tagWidth = (width - 2.f * (tagInset + tagGap)) / 3.f;
    const float x = panel.left + tagInset + static_cast<float>(index % 3) * (tagWidth + tagGap);
    const float y = panel.top + 31.f + static_cast<float>(index / 3) * tagPitch;
    return D2D1::RectF(x, y, x + tagWidth, y + tagHeight);
}

float IslandWidgetsPage::Layout::StylesTop() const {
    return Panel(false).bottom + 20.f;
}

D2D1_RECT_F IslandWidgetsPage::Layout::Category(std::size_t index) const {
    const float x = center - width / 2.f + 3.f;
    const float y = StylesTop() + 31.f;
    // Split the remaining space evenly after reserving room for each label.
    const auto& items = IslandController::AvailableWidgets();
    float remaining = width - 6.f, before = 0.f;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const float label = CategoryLabelWidth(items[i], english);
        remaining -= label;
        if (i < index) before += label;
    }
    const float padding = remaining / static_cast<float>(items.size());
    const float left = x + before + static_cast<float>(index) * padding;
    return D2D1::RectF(left, y, left + CategoryLabelWidth(items[index], english) + padding,
        y + (StackedCategories() ? 44.f : 32.f));
}

D2D1_RECT_F IslandWidgetsPage::Layout::Style(std::size_t index, std::size_t count) const {
    const float gap = 10.f;
    const std::size_t columns = count > 2 ? 3 : 2;
    const float cardWidth = (width + gap) / static_cast<float>(columns) - gap;
    const float imageHeight = std::min((cardWidth - 10.f) * (288.f / 400.f), 145.f);
    const float rowHeight = imageHeight + 43.f;
    const float x = center - width / 2 + static_cast<float>(index % columns) * (cardWidth + gap);
    const float y = Category(0).bottom + 14.f + static_cast<float>(index / columns) * rowHeight;
    return D2D1::RectF(x, y, x + cardWidth, y + rowHeight - 5.f);
}

float IslandWidgetsPage::Layout::StylesBottom(std::size_t count) const {
    return Style(count - 1, count).bottom + 17.f;
}

void IslandWidgetsPage::TagMotion::Advance(float targetX, float targetY, bool held,
        bool animate, MotionValue::TimePoint now) {
    const int travel = held || !animate ? 0 : (elevation > 0 ? 190 : 170);
    SampleMotion(column, x, targetX, now, travel);
    SampleMotion(row, y, targetY, now, travel);
    SampleMotion(lift, elevation, held ? 1.f : 0.f, now, animate ? (held ? 100 : 190) : 0);
}

bool IslandWidgetsPage::TagMotion::Active(MotionValue::TimePoint now) const {
    return column.Active(now) || row.Active(now) || lift.Active(now);
}

bool IslandWidgetsPage::StyleGroup::Active(MotionValue::TimePoint now) const {
    return visibility.Active(now) || std::any_of(tiles.begin(), tiles.end(),
        [now](const StyleTile& tile) { return tile.check.Active(now); });
}

void IslandWidgetsPage::ResetTags() {
    tagMotion_ = {};
    floatingWidget_ = NoDrag;
}

std::size_t IslandWidgetsPage::PreviewSlot(std::size_t index) const {
    if (!dragMoved_ || !dropAllowed_) return index;
    if (index == dragIndex_) return dragTargetIndex_;
    if (dragIndex_ < index && index <= dragTargetIndex_) return index - 1;
    if (dragTargetIndex_ <= index && index < dragIndex_) return index + 1;
    return index;
}

D2D1_RECT_F IslandWidgetsPage::VisibleTag(const Layout& box, std::size_t index) const {
    const auto& motion = tagMotion_[WidgetIndex(display_.expandedWidgets[index])];
    if (!motion.column.Initialized()) return box.Tag(true, index);
    const auto first = box.Tag(true, 0);
    const float step = first.right - first.left + Layout::tagGap;
    const float dx = motion.x * step, dy = motion.y * Layout::tagPitch - TagLift * motion.elevation;
    return D2D1::RectF(first.left + dx, first.top + dy, first.right + dx, first.bottom + dy);
}

void IslandWidgetsPage::Build() {
    const auto next = island_.PreviewDisplay();
    if (next != display_ || frameLanguage_ != language_) {
        const bool languageChanged = frameLanguage_ != language_;
        if (next.expandedWidgets != display_.expandedWidgets) ResetTags();
        display_ = next;
        frameLanguage_ = language_;
        foreground_.Reset();
        compactForeground_.Reset();
        if (languageChanged) {
            categoryMotion_ = {};
            styleGroups_ = {};
        }
        interactionMessage_ = labels::Empty;
    }
    compactEditor_.Refresh(language_);
}

std::vector<IslandWidgetsPage::Widget> IslandWidgetsPage::AvailableWidgets() const {
    const auto& released = IslandController::AvailableWidgets();
    std::vector<Widget> result;
    for (const auto widget : released) {
        if (!dynamic_island::HasExpandedWidget(display_.expandedWidgets, widget))
            result.push_back(widget);
    }
    return result;
}

std::vector<IslandWidgetsPage::Widget> IslandWidgetsPage::KeyboardWidgets() const {
    std::vector<Widget> result = display_.expandedWidgets;
    const auto available = AvailableWidgets();
    result.insert(result.end(), available.begin(), available.end());
    return result;
}

void IslandWidgetsPage::ReleaseGraphics() {
    ResetTags();
    foreground_.Reset();
    compactForeground_.Reset();
    backdrop_.Reset();
    clockIcon_.Reset();
    styleGroups_ = {};
    categoryMotion_ = {};
    compactEditor_.ReleaseGraphics();
    previewTransition_.Snap(expanded_ ? 1.f : 0.f);
    paintedExpansion_ = expanded_ ? 1.f : 0.f;
    dragIndex_ = NoDrag;
    dragMoved_ = dropAllowed_ = false;
    interactionMessage_ = labels::Empty;
    keyboard_ = false;
    keyboardFocus_ = -2;
}

IslandWidgetsPage::ComPtr<ID2D1Bitmap> IslandWidgetsPage::DecodeResource(
    SettingsCanvas& canvas, int resourceId) {
    const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (!resource) return {};
    const auto loaded = LoadResource(nullptr, resource);
    if (!loaded) return {};
    const auto bytes = static_cast<BYTE*>(LockResource(loaded));
    return canvas.DecodeBitmap(imaging_.Get(), bytes, SizeofResource(nullptr, resource));
}

void IslandWidgetsPage::PrepareImages(SettingsCanvas& canvas) {
    if (weatherRevision_ != island_.WeatherRevision()) {
        weatherRevision_ = island_.WeatherRevision();
        if (platform::windows::ExpandedIslandWeather(display_))
            foreground_.Reset();
        if (dynamic_island::WeatherCompactWidget(display_.leftWidget) ||
            dynamic_island::WeatherCompactWidget(display_.rightWidget))
            compactForeground_.Reset();
        compactEditor_.InvalidateWeather();
    }
    if (!backdrop_)
        backdrop_ = DecodeResource(canvas, IDR_ISLAND_BACKDROP);
    if (!clockIcon_)
        clockIcon_ = DecodeResource(canvas, IDR_ISLAND_CLOCK_ICON);
    if (display_.expandedWidgets.empty()) {
        foreground_.Reset();
    } else if (!foreground_) {
        const auto frame = island_.Preview(true);
        if (frame.width && frame.height && !frame.pixels.pixels.empty()) {
            const auto format = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            canvas.target->CreateBitmap(D2D1::SizeU(frame.width, frame.height), frame.pixels.pixels.data(),
                frame.width * 4, format, foreground_.GetAddressOf());
        }
    }
    if (!compactForeground_) {
        const auto frame = island_.Preview(false);
        if (frame.width && frame.height && !frame.pixels.pixels.empty()) {
            const auto format = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            canvas.target->CreateBitmap(D2D1::SizeU(frame.width, frame.height),
                frame.pixels.pixels.data(), frame.width * 4, format,
                compactForeground_.GetAddressOf());
        }
    }

}

D2D1_RECT_F IslandWidgetsPage::PreviewBounds(const Layout& box,
    const ComPtr<ID2D1Bitmap>& bitmap, bool expanded, float transitionOffset) const {
    if (!bitmap) return D2D1::RectF(0, 0, 0, 0);
    const auto size = bitmap->GetSize();
    const float shapeOffset = display_.shape == platform::windows::IslandShape::Standard ? .09f : .135f;
    const float top = box.top + box.height * shapeOffset + transitionOffset;
    const float maxHeight = std::max(32.f, box.bottom - (box.top + box.height * shapeOffset) - 45.f);
    const float scale = std::min({box.width * .83f / size.width, maxHeight / size.height,
                                  expanded ? .55f : .86f});
    const float halfWidth = size.width * scale * .5f;
    return D2D1::RectF(box.center - halfWidth, top,
        box.center + halfWidth, top + size.height * scale);
}

float IslandWidgetsPage::Bottom(PageBounds b) const {
    const Layout box(b, display_.expandedWidgets.size(), AvailableWidgets().size(), language_ == "en");
    if (!expanded_) return compactEditor_.Bottom(b, box.panels);
    // Keep the tab under the pointer when switching from two rows of clock
    // styles to one row. Scrolling back up removes the spare space.
    const auto content = box.StylesBottom(StylesFor(styleWidget_).size());
    const float fullGrid = box.StylesBottom(StylesFor(Widget::Clock).size());
    return std::max(content, std::min(b.scroll + b.height - 12.f, fullGrid));
}

void IslandWidgetsPage::DrawComponents(SettingsCanvas& canvas, const Layout& box,
    PageBounds, bool focused) {
    const Palette palette;
    const float left = box.center - box.width / 2.f, right = box.center + box.width / 2.f;
    const float top = box.panels;
    for (float x : {left + 4, left + 11})
        for (float y : {top + 5, top + 12})
            canvas.DrawRoundRect(x, y, x + 4.5f, y + 4.5f, 1.f, palette.secondary, 1.15f);
    const float split = left + (language_ == "en" ? 158.f : 122.f);
    canvas.Text(ExpandedWidgets.For(language_), canvas.semibold.Get(),
        left + 24, top, split - 4, top + 22, palette.text);
    const auto alignment = canvas.noteCentered->GetTextAlignment();
    canvas.noteCentered->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    canvas.Text(TapOrDrag.For(language_), canvas.noteCentered.Get(),
        split, top, right - 3, top + 22, palette.secondary);
    canvas.noteCentered->SetTextAlignment(alignment);

    const auto drawPanel = [&](Text title, bool selected, const std::vector<Widget>& items) {
        const auto panel = box.Panel(selected);
        const float y = panel.top;
        canvas.FillRoundRect(left, y, right, panel.bottom, 12, palette.card);
        const auto heading = std::wstring(title.For(language_)) + L"  " +
            std::to_wstring(items.size());
        if (selected)
            canvas.FillRoundRect(left + 11, y + 13, left + 30, y + 19, 3, palette.text);
        else
            canvas.DrawRoundRect(left + 11, y + 13, left + 30, y + 19, 3, palette.tertiary, 1.2f);
        canvas.Text(heading.c_str(), canvas.body.Get(),
            left + 37, y + 3, right - 8, y + 28, palette.secondary);
        if (items.empty()) {
            canvas.Text((selected ? EmptyIsland : AllAdded).For(language_), canvas.noteCentered.Get(),
                left + 10, y + 30, right - 10, panel.bottom - 10, palette.secondary);
            return;
        }
        const auto now = MotionValue::Clock::now();
        std::size_t floatingIndex = NoDrag;
        if (selected) {
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto id = WidgetIndex(items[i]);
                const auto slot = PreviewSlot(i);
                const bool held = dragMoved_ && dragIndex_ == i;
                auto& motion = tagMotion_[id];
                if (i != dragIndex_ || held) {
                    motion.Advance(held ? dragColumn_ : static_cast<float>(slot % 3),
                        held ? dragRow_ : static_cast<float>(slot / 3), held, animationsEnabled_, now);
                }
                if (id == floatingWidget_) {
                    if (i == dragIndex_ || motion.Active(now)) floatingIndex = i;
                    else floatingWidget_ = NoDrag;
                }
            }
            if (dragMoved_ && dropAllowed_) {
                const auto gap = box.Tag(true, dragTargetIndex_);
                canvas.FillRoundRect(gap.left, gap.top, gap.right, gap.bottom, 14.f,
                    D2D1::ColorF(0x3478F6, .08f));
                canvas.DrawRoundRect(gap.left, gap.top, gap.right, gap.bottom, 14.f,
                    D2D1::ColorF(0x3478F6, .45f), 1.4f);
            }
        }
        const auto drawTag = [&](std::size_t i) {
            const auto tag = selected ? VisibleTag(box, i) : box.Tag(false, i);
            const float cy = (tag.top + tag.bottom) * .5f;
            const auto index = i + (selected ? 0 : box.selectedCount);
            const bool highlight = focused && keyboard_ && keyboardFocus_ == static_cast<int>(index);
            const float lift = selected ? tagMotion_[WidgetIndex(items[i])].elevation : 0.f;
            const auto fill = selected ? D2D1::ColorF(0xE9F1FF) : palette.white;
            const auto border = selected ? D2D1::ColorF(0xCCD9EF) : D2D1::ColorF(0xE0E2E5);
            const float grow = 2.f * lift;
            if (lift > 0.f) {
                // A small soft shadow under the lifted pill; no extra render target.
                for (int n = 5; n >= 1; --n) {
                    const float spread = grow + static_cast<float>(n);
                    canvas.FillRoundRect(tag.left - spread, tag.top + 4.f - spread,
                        tag.right + spread, tag.bottom + 4.f + spread, 14.f + spread,
                        D2D1::ColorF(0x16386F, .012f * static_cast<float>(6 - n) * lift));
                }
            }
            canvas.FillRoundRect(tag.left - grow, tag.top - lift, tag.right + grow, tag.bottom + lift,
                14.f + lift, fill);
            if (lift > 0.f)
                canvas.FillRoundRect(tag.left - grow, tag.top - lift, tag.right + grow, tag.bottom + lift,
                    14.f + lift, D2D1::ColorF(0xFFFFFF, .75f * lift));
            const auto stroke = highlight ? palette.selected : D2D1::ColorF(
                border.r + (palette.selected.r - border.r) * lift,
                border.g + (palette.selected.g - border.g) * lift,
                border.b + (palette.selected.b - border.b) * lift);
            canvas.DrawRoundRect(tag.left - grow, tag.top - lift, tag.right + grow, tag.bottom + lift,
                14.f + lift, stroke, highlight ? 1.7f : 1.f + .6f * lift);
            const auto action = selected ? palette.secondary : palette.selected;
            const bool tight = box.english && tag.right - tag.left < 140.f;
            const float cx = tag.left + (tight ? 11.f : 14.f);
            canvas.SetBrush(action);
            canvas.target->DrawEllipse(D2D1::Ellipse({cx, cy}, 6.5f, 6.5f), canvas.brush.Get(), 1.1f);
            canvas.target->DrawLine({cx - 3, cy}, {cx + 3, cy}, canvas.brush.Get(), 1.2f);
            if (!selected)
                canvas.target->DrawLine({cx, cy - 3}, {cx, cy + 3}, canvas.brush.Get(), 1.2f);
            const float iconX = tag.left + (tight ? 29.f : 34.f);
            WidgetIcon(canvas, items[i], clockIcon_.Get(), iconX, cy);
            canvas.Text(WidgetNames[WidgetIndex(items[i])].For(language_), canvas.body.Get(),
                iconX + (tight ? 11.f : 13.f), tag.top, tag.right - 5, tag.bottom, palette.text);
            if (dragIndex_ == i && selected && !dragMoved_)
                canvas.FillRoundRect(tag.left, tag.top, tag.right, tag.bottom,
                    14.f, D2D1::ColorF(0x3478F6, .12f));
        };
        for (std::size_t i = 0; i < items.size(); ++i)
            if (i != floatingIndex) drawTag(i);
        if (floatingIndex != NoDrag) drawTag(floatingIndex);
    };
    drawPanel(InIsland, true, display_.expandedWidgets);
    drawPanel(Available, false, AvailableWidgets());
}

int IslandWidgetsPage::CategoryIndex() const {
    const auto& items = IslandController::AvailableWidgets();
    return static_cast<int>(std::find(items.begin(), items.end(), styleWidget_) - items.begin());
}

void IslandWidgetsPage::SelectCategory(int index) {
    const auto& items = IslandController::AvailableWidgets();
    if (index < 0 || index >= static_cast<int>(items.size()) || items[index] == styleWidget_) return;
    // Restart even partially departing groups together so their widths still
    // sum to one viewport when a third category interrupts the slide.
    for (auto& group : styleGroups_)
        if (group.visibility.Initialized()) group.visibility.Snap(group.weight);
    styleWidget_ = items[index];
    interactionMessage_ = labels::Empty;
}

int IslandWidgetsPage::CurrentStyle(Widget widget) const {
    if (widget == Widget::Clock) return static_cast<int>(display_.clockStyle);
    // The first desktop calendar follows Default in the grid, while the
    // serialized enum retains the retired almanac slot for compatibility.
    if (widget == Widget::CalendarWeather && display_.calendarStyle >= IslandCalendarStyle::Tile)
        return 1 + static_cast<int>(display_.calendarStyle) - static_cast<int>(IslandCalendarStyle::Tile);
    if (widget == Widget::Music) return static_cast<int>(display_.musicStyle);
    return 0;
}

bool IslandWidgetsPage::ChooseStyle(int index, bool navigating) {
    const auto& cards = StylesFor(styleWidget_);
    if (index < 0 || index >= static_cast<int>(cards.size())) return false;
    if (cards[index].MembersOnly() && !island_.Member()) {
        // Arrow keys can move past a gated tile. Activate it with Enter or Space.
        if (!navigating && requireMembership_) requireMembership_();
        return navigating;
    }
    auto next = display_;
    if (styleWidget_ == Widget::Clock) next.clockStyle = static_cast<IslandClockStyle>(index);
    if (styleWidget_ == Widget::CalendarWeather)
        next.calendarStyle = index == 0 ? IslandCalendarStyle::Default :
            static_cast<IslandCalendarStyle>(static_cast<int>(IslandCalendarStyle::Tile) + index - 1);
    if (styleWidget_ == Widget::Music) next.musicStyle = static_cast<IslandMusicStyle>(index);
    return Commit(next);
}

void IslandWidgetsPage::DrawStyles(SettingsCanvas& canvas, const Layout& box, bool focused) {
    const Palette palette;
    const float left = box.center - box.width / 2.f, right = box.center + box.width / 2.f;
    const float top = box.StylesTop();
    const auto& items = IslandController::AvailableWidgets();
    const int categoryFocus = static_cast<int>(box.selectedCount + box.availableCount);
    canvas.Text(WidgetStyles.For(language_), canvas.semibold.Get(),
        left + 3, top, left + 134, top + 22, palette.text);
    const auto alignment = canvas.noteCentered->GetTextAlignment();
    canvas.noteCentered->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    canvas.Text(StyleDoesNotAdd.For(language_), canvas.noteCentered.Get(),
        left + 135, top, right - 3, top + 22, palette.secondary);
    canvas.noteCentered->SetTextAlignment(alignment);

    const auto bar = box.Category(0);
    canvas.FillRoundRect(left, bar.top - 3, right, bar.bottom + 3, 12, D2D1::ColorF(0xEFF0F2));
    const auto now = MotionValue::Clock::now();
    const int duration = animationsEnabled_ ? 200 : 0;
    SampleMotion(categoryMotion_, paintedCategory_, static_cast<float>(CategoryIndex()), now, duration);
    const auto current = static_cast<std::size_t>(paintedCategory_);
    const auto from = box.Category(current);
    const auto to = box.Category(std::min(current + 1, items.size() - 1));
    const float progress = paintedCategory_ - static_cast<float>(current);
    const float x1 = from.left + (to.left - from.left) * progress;
    const float x2 = from.right + (to.right - from.right) * progress;
    canvas.FillRoundRect(x1, bar.top + 1, x2, bar.bottom + 1.5f, 9, D2D1::ColorF(0x182338, .09f));
    canvas.FillRoundRect(x1, bar.top, x2, bar.bottom, 9, palette.white);
    if (focused && keyboard_ && keyboardFocus_ == categoryFocus)
        canvas.DrawRoundRect(x1, bar.top, x2, bar.bottom, 9, palette.selected, 1.5f);
    using Matrix = D2D1::Matrix3x2F;
    D2D1_MATRIX_3X2_F original;
    canvas.target->GetTransform(&original);
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto tab = box.Category(i);
        const auto mid = (tab.left + tab.right) * .5f;
        const auto name = WidgetNames[WidgetIndex(items[i])].For(language_);
        auto& group = styleGroups_[WidgetIndex(items[i])];
        SampleMotion(group.visibility, group.weight, items[i] == styleWidget_ ? 1.f : 0.f, now, duration);
        const float weight = group.weight;
        const bool stacked = box.StackedCategories();
        const float iconX = stacked ? mid : mid - (CategoryLabelWidth(items[i], box.english) + 5.f) * .5f;
        const float iconY = stacked ? tab.top + 12.f : (tab.top + tab.bottom) * .5f;
        const float scale = 1.f + .125f * weight;
        canvas.target->SetTransform(Matrix::Scale(scale, scale, {iconX, iconY}) * original);
        WidgetIcon(canvas, items[i], clockIcon_.Get(), iconX, iconY);
        canvas.target->SetTransform(original);
        const auto text = [&](IDWriteTextFormat* format, D2D1_COLOR_F color) {
            if (stacked)
                canvas.Text(name, box.width < 470.f ? canvas.noteCentered.Get() : canvas.centered.Get(),
                    tab.left, tab.top + 20.f, tab.right, tab.bottom - 1, color);
            else canvas.Text(name, format, iconX + 13.f, tab.top, tab.right - 2, tab.bottom, color);
        };
        if (weight < 1.f) text(canvas.body.Get(), D2D1::ColorF(0x626268, 1.f - weight));
        if (weight > 0.f) text(canvas.semibold.Get(), D2D1::ColorF(0x242428, weight));
    }

    // Each visible group owns its share of one viewport, in tab order. Two
    // groups slide edge to edge. A third tap can split the same viewport
    // again without overlapping labels or jumping back to a settled frame.
    const float stride = box.width + 10.f;
    float prefix = 0.f;
    for (const auto widget : items) {
        auto& group = styleGroups_[WidgetIndex(widget)];
        if (group.weight <= 0.f) {
            group.tiles.clear();
            continue;
        }
        const float end = prefix + group.weight;
        if (group.weight < 1.f) {
            const auto clip = D2D1::RectF(left - 5.f + prefix * stride, bar.bottom + 4.f,
                left - 5.f + end * stride, box.StylesBottom(StylesFor(widget).size()));
            canvas.target->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
            canvas.target->SetTransform(Matrix::Translation((prefix + end - 1.f) * stride, 0) * original);
        }
        DrawStyleTiles(canvas, box, widget, group, focused && widget == styleWidget_, now);
        if (group.weight < 1.f) {
            canvas.target->SetTransform(original);
            canvas.target->PopAxisAlignedClip();
        }
        prefix = end;
    }
}

void IslandWidgetsPage::DrawStyleTiles(SettingsCanvas& canvas, const Layout& box, Widget widget,
        StyleGroup& group, bool focused, MotionValue::TimePoint now) {
    const Palette palette;
    const auto& styles = StylesFor(widget);
    const int categoryFocus = static_cast<int>(box.selectedCount + box.availableCount);
    if (group.tiles.empty()) {
        group.tiles.resize(styles.size());
        std::optional<WidgetGalleryPreview> preview;
        for (std::size_t i = 0; i < styles.size(); ++i) {
            const auto& style = styles[i];
            auto& image = group.tiles[i].image;
            if (!style.desktop) {
                image = DecodeResource(canvas, box.english ? style.englishImage : style.image);
                continue;
            }
            if (!preview) preview.emplace();
            platform::windows::WidgetBitmap frame;
            const bool sharedIslandMaterial=widget==Widget::System||widget==Widget::Clock||widget==Widget::CalendarWeather;
            if (preview->Render(*style.desktop, widget == Widget::System ? 144 : 96,
                    frame, sharedIslandMaterial)) {
                const auto props = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                canvas.target->CreateBitmap(D2D1::SizeU(frame.width, frame.height), frame.pixels.data(),
                    frame.width * 4, props, image.GetAddressOf());
            }
        }
    }
    const float imageInset = 5.f;
    for (std::size_t i = 0; i < styles.size(); ++i) {
        const auto card = box.Style(i, styles.size());
        const float x = card.left, y = card.top, bottom = card.bottom;
        const float cardWidth = card.right - x, imageHeight = bottom - y - 38.f;
        canvas.FillRoundRect(x, y, card.right, bottom, 11, D2D1::ColorF(0xF5F6F8));
        auto& tile = group.tiles[i];
        if (tile.image) {
            const auto size = tile.image->GetSize();
            float previewWidth = cardWidth - imageInset * 2.f, previewHeight = imageHeight;
            if (widget == Widget::System) {
                // Fit the original ring artwork inside the same frame as the island's performance slot.
                constexpr float ratio = 276.f / 144.f;
                previewWidth = std::min(previewWidth, previewHeight * ratio);
                previewHeight = previewWidth / ratio;
                const float left = x + (cardWidth - previewWidth) / 2.f;
                const float top = y + imageInset + (imageHeight - previewHeight) / 2.f;
                canvas.FillRoundRect(left, top, left + previewWidth, top + previewHeight,
                    previewWidth * .0625f, D2D1::ColorF(0x000000));
                if (!styles[i].desktop) previewWidth *= .94f;
            }
            const float scale = std::min(previewWidth / size.width, previewHeight / size.height);
            const float width = size.width * scale, height = size.height * scale;
            const float imageX = x + (cardWidth - width) / 2.f;
            const float imageY = y + imageInset + (imageHeight - height) / 2.f;
            if (styles[i].desktop && widget != Widget::System) {
                const auto color=widget==Widget::Clock||widget==Widget::CalendarWeather?0x000000:0x252d3b;
                canvas.FillRoundRect(imageX, imageY, imageX + width, imageY + height, 9.f, D2D1::ColorF(color));
            }
            canvas.target->DrawBitmap(tile.image.Get(),
                D2D1::RectF(imageX, imageY, imageX + width, imageY + height));
            if (styles[i].MembersOnly()) membership::Badge(canvas, imageX + 5.f, imageY + 5.f);
        }
        canvas.Text(styles[i].name.For(language_), canvas.body.Get(),
            x + 8, bottom - 30, card.right - 26, bottom - 1, palette.text);
        const bool selected = CurrentStyle(widget) == static_cast<int>(i);
        SampleMotion(tile.check, tile.checked, selected ? 1.f : 0.f, now, animationsEnabled_ ? 160 : 0);
        const bool hasFocus = keyboard_ && focused &&
            keyboardFocus_ == categoryFocus + 1 + static_cast<int>(i);
        const float cx = card.right - 15.f, cy = bottom - 15.f;
        if (tile.checked < 1.f) {
            auto ring = palette.divider;
            ring.a = 1.f - tile.checked;
            canvas.SetBrush(ring);
            canvas.target->DrawEllipse(D2D1::Ellipse({cx, cy}, 6.5f, 6.5f), canvas.brush.Get(), 1.1f);
        }
        if (tile.checked > 0.f) {
            auto tint = palette.selected;
            tint.a = tile.checked;
            canvas.DrawRoundRect(x, y, card.right, bottom, 11, tint, 1.7f);
            const float radius = 4.f + 3.f * tile.checked;
            canvas.FillEllipse(cx, cy, radius, radius, tint);
            CheckMark(canvas, cx, cy, tile.checked);
        }
        if (hasFocus)
            canvas.DrawRoundRect(x + 2, y + 2, card.right - 2, bottom - 2, 9,
                palette.secondary, 1.2f);
    }
}

void IslandWidgetsPage::Paint(SettingsCanvas& canvas, PageBounds bounds, bool focused) {
    PrepareImages(canvas);
    const Layout box(bounds, display_.expandedWidgets.size(), AvailableWidgets().size(), language_ == "en");
    const Palette palette;
    if (backdrop_)
        canvas.target->DrawBitmap(backdrop_.Get(), D2D1::RectF(
            box.center - box.width / 2, box.top, box.center + box.width / 2, box.bottom));
    else
        canvas.FillRoundRect(box.center - box.width / 2, box.top,
            box.center + box.width / 2, box.bottom, 13, D2D1::ColorF(0xA9BCCF));

    const auto now = MotionValue::Clock::now();
    const float progress = previewTransition_.Value(now);
    paintedExpansion_ = progress;
    const auto compactRect = PreviewBounds(box, compactForeground_, false);
    const auto expandedRect = foreground_ ? PreviewBounds(box, foreground_, true) : compactRect;
    const auto mix = [progress](float from, float to) { return from + (to - from) * progress; };
    const auto rect = D2D1::RectF(mix(compactRect.left, expandedRect.left),
        mix(compactRect.top, expandedRect.top), mix(compactRect.right, expandedRect.right),
        mix(compactRect.bottom, expandedRect.bottom));
    if (compactForeground_ && progress < 1.f)
        canvas.target->DrawBitmap(compactForeground_.Get(), rect, 1.f - progress);
    if (foreground_ && progress > 0.f)
        canvas.target->DrawBitmap(foreground_.Get(), rect, progress);

    const float tabY = box.bottom - 14.f, tabWidth = Layout::tab;
    canvas.FillRoundRect(box.center - tabWidth - 9, tabY - 23,
        box.center + tabWidth + 9, tabY + 24, 22, palette.page);
    canvas.FillRect(box.center - tabWidth - 9, tabY,
        box.center + tabWidth + 9, tabY + 14, palette.page);
    canvas.Segmented(box.center - tabWidth, tabY - 13.5f, box.center + tabWidth,
        tabY + 13.5f, {Compact.For(language_), Expanded.For(language_)},
        expanded_ ? 1 : 0, focused && keyboard_ && keyboardFocus_ == -1,
        ExpandedTabMotionId);

    if (expanded_) {
        DrawComponents(canvas, box, bounds, focused);
        DrawStyles(canvas, box, focused);
    } else compactEditor_.Paint(canvas, bounds, box.panels, focused);
}

void IslandWidgetsPage::SetExpanded(bool expanded) {
    if (expanded_ == expanded) return;
    ResetTags();
    categoryMotion_ = {};
    if (!expanded) styleGroups_ = {};
    compactEditor_.ReleaseGraphics();
    compactEditor_.Refresh(language_);
    const float target = expanded ? 1.f : 0.f;
    previewTransition_.Snap(paintedExpansion_);
    if (animationsEnabled_)
        previewTransition_.Retarget(target, MotionValue::Clock::now(), MotionValue::Duration(210));
    else previewTransition_.Snap(target);
    expanded_ = expanded;
    interactionMessage_ = labels::Empty;
    keyboardFocus_ = -1;
}

bool IslandWidgetsPage::Commit(const platform::windows::IslandDisplay& next) {
    const auto previous = display_;
    if (next == previous) {
        interactionMessage_ = labels::Empty;
        return true;
    }
    auto committed = island_.Display();
    if (next.expandedWidgets != previous.expandedWidgets)
        committed.expandedWidgets = next.expandedWidgets;
    if (next.clockStyle != previous.clockStyle)
        committed.clockStyle = next.clockStyle;
    if (next.calendarStyle != previous.calendarStyle)
        committed.calendarStyle = next.calendarStyle;
    if (next.musicStyle != previous.musicStyle)
        committed.musicStyle = next.musicStyle;
    if (!island_.SetDisplay(committed)) {
        display_ = island_.PreviewDisplay();
        foreground_.Reset();
        compactForeground_.Reset();
        interactionMessage_ = SaveFailed;
        return false;
    }
    if (next.expandedWidgets.size() != previous.expandedWidgets.size()) ResetTags();
    foreground_.Reset();
    compactForeground_.Reset();
    display_ = island_.PreviewDisplay();
    interactionMessage_ = labels::Empty;
    return true;
}

bool IslandWidgetsPage::ComponentAt(PageBounds bounds, float x, float y, ComponentHit& result) const {
    const auto& selected = display_.expandedWidgets;
    const auto available = AvailableWidgets();
    const Layout box(bounds, selected.size(), available.size());
    y += bounds.scroll;
    const auto contains = [x, y](D2D1_RECT_F item) {
        return x >= item.left && x <= item.right && y >= item.top && y <= item.bottom;
    };
    // While tags overlap, the last one painted wins, including during landing.
    bool hit = false;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        if (!contains(VisibleTag(box, i))) continue;
        result = {selected[i], i, true};
        if (WidgetIndex(selected[i]) == floatingWidget_) return true;
        hit = true;
    }
    if (hit) return true;
    for (std::size_t i = 0; i < available.size(); ++i) {
        if (!contains(box.Tag(false, i))) continue;
        result = {available[i], i, false};
        return true;
    }
    return false;
}

int IslandWidgetsPage::StyleControlAt(const Layout& box, float x, float y) const {
    const auto contains = [x, y](D2D1_RECT_F rect) {
        return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
    };
    const auto categories = IslandController::AvailableWidgetCount();
    for (std::size_t i = 0; i < categories; ++i)
        if (contains(box.Category(i))) return static_cast<int>(i);
    // Follow the last painted position and clip of the selected category.
    float prefix = 0.f;
    for (const auto widget : IslandController::AvailableWidgets()) {
        const float weight = styleGroups_[WidgetIndex(widget)].weight;
        if (widget != styleWidget_) {
            prefix += weight;
            continue;
        }
        if (weight <= 0.f) return -1;
        const auto count = StylesFor(widget).size();
        float offset = 0.f;
        if (weight < 1.f) {
            const float stride = box.width + 10.f, end = prefix + weight;
            const auto clip = D2D1::RectF(box.center - box.width / 2.f - 5.f + prefix * stride,
                box.Category(0).bottom + 4.f,
                box.center - box.width / 2.f - 5.f + end * stride, box.StylesBottom(count));
            if (!contains(clip)) return -1;
            offset = (prefix + end - 1.f) * stride;
        }
        for (std::size_t i = 0; i < count; ++i) {
            auto card = box.Style(i, count);
            card.left += offset;
            card.right += offset;
            if (contains(card)) return static_cast<int>(categories + i);
        }
        break;
    }
    return -1;
}

bool IslandWidgetsPage::Hit(PageBounds bounds, float x, float y) const {
    if (y < 52.f) return false;
    const Layout box(bounds, display_.expandedWidgets.size(), AvailableWidgets().size(), language_ == "en");
    const float contentY = y + bounds.scroll;
    if (box.Tabs(x, contentY)) return true;
    if (!expanded_) return compactEditor_.Hit(bounds, box.panels, x, y);
    ComponentHit component;
    return expanded_ && (ComponentAt(bounds, x, y, component) ||
        StyleControlAt(box, x, contentY) >= 0);
}

bool IslandWidgetsPage::Click(HWND hwnd, PageBounds bounds, float x, float y) {
    keyboard_ = false;
    interactionMessage_ = labels::Empty;
    if (!Hit(bounds, x, y)) return false;
    const Layout box(bounds, display_.expandedWidgets.size(), AvailableWidgets().size(), language_ == "en");
    const float contentY = y + bounds.scroll;
    if (box.Tabs(x, contentY)) {
        SetExpanded(x >= box.center);
        return true;
    }
    if (!expanded_) return compactEditor_.Click(hwnd, bounds, box.panels, x, y);

    ComponentHit component;
    if (expanded_ && ComponentAt(bounds, x, y, component)) {
        if (component.selected) {
            dragIndex_ = component.selectedIndex;
            dragTargetIndex_ = component.selectedIndex;
            dragStartX_ = x;
            dragStartY_ = contentY;
            const auto tag = VisibleTag(box, dragIndex_);
            auto& motion = tagMotion_[WidgetIndex(component.widget)];
            grabX_ = x - tag.left;
            grabY_ = contentY - tag.top - TagLift * motion.elevation;
            dragMoved_ = dropAllowed_ = false;
            SetCapture(hwnd);
            if (GetCapture() != hwnd) dragIndex_ = NoDrag;
            else if (motion.column.Initialized()) {
                // Catch a moving tag where it was pressed, even before the drag threshold.
                motion.column.Snap(motion.x);
                motion.row.Snap(motion.y);
                motion.lift.Snap(motion.elevation);
            }
        } else {
            auto next = display_;
            if (next.expandedWidgets.size() >= 5) {
                interactionMessage_ = CapacityReached;
                return true;
            }
            next.expandedWidgets.push_back(component.widget);
            Commit(next);
        }
        return true;
    }

    const int control = expanded_ ? StyleControlAt(box, x, contentY) : -1;
    if (control >= 0) {
        const int categoryCount = static_cast<int>(IslandController::AvailableWidgetCount());
        const int categoryFocus = static_cast<int>(box.selectedCount + box.availableCount);
        if (control < categoryCount) {
            SelectCategory(control);
            keyboardFocus_ = categoryFocus;
        } else {
            const int index = control - categoryCount;
            ChooseStyle(index);
            keyboardFocus_ = categoryFocus + 1 + index;
        }
        return true;
    }
    return false;
}

bool IslandWidgetsPage::Dragging() const {
    return dragIndex_ != NoDrag || compactEditor_.Dragging();
}

void IslandWidgetsPage::Cancel(HWND hwnd) {
    compactEditor_.Cancel(hwnd);
    if (dragIndex_ != NoDrag) {
        dragIndex_ = NoDrag;
        dragMoved_ = dropAllowed_ = false;
        if (GetCapture() == hwnd) ReleaseCapture();
    }
    SettingsPage::Cancel(hwnd);
}

bool IslandWidgetsPage::Drag(HWND hwnd, PageBounds bounds, float x, float y, bool finish) {
    if (!expanded_) {
        const Layout box(bounds, display_.expandedWidgets.size(), AvailableWidgets().size(), language_ == "en");
        return compactEditor_.Drag(hwnd, bounds, box.panels, x, y, finish);
    }
    if (!Dragging()) return false;
    const float contentY = y + bounds.scroll;
    if (std::abs(x - dragStartX_) >= 4.f || std::abs(contentY - dragStartY_) >= 4.f)
        dragMoved_ = true;
    if (dragMoved_) {
        const Layout box(bounds, display_.expandedWidgets.size(), AvailableWidgets().size());
        const auto first = box.Tag(true, 0);
        const auto panel = box.Panel(true);
        const float columnStep = first.right - first.left + Layout::tagGap;
        const auto last = box.selectedCount - 1;
        floatingWidget_ = WidgetIndex(display_.expandedWidgets[dragIndex_]);
        dragColumn_ = std::clamp(x - grabX_ - first.left, -4.f, 2.f * columnStep + 4.f) / columnStep;
        dragRow_ = std::clamp(contentY - grabY_ - first.top, -3.f,
            static_cast<float>(last / 3) * Layout::tagPitch + 7.f) / Layout::tagPitch;
        dropAllowed_ = y >= 52.f && y < bounds.height && x >= panel.left && x <= panel.right &&
            contentY >= first.top - 5.f && contentY < panel.bottom - 3.f;
        if (dropAllowed_) {
            // Use the fixed grid, not the moving neighbors. Allow a little travel
            // past a boundary so a small pointer wobble cannot flip the order.
            const auto nearest = [](float offset, float pitch, std::size_t previous, std::size_t limit) {
                const float delta = offset - static_cast<float>(previous) * pitch;
                if (std::abs(delta) <= pitch * .5f + 4.f) return previous;
                return static_cast<std::size_t>(std::clamp(std::round(offset / pitch),
                    0.f, static_cast<float>(limit)));
            };
            const auto row = nearest(contentY - (first.top + first.bottom) * .5f,
                Layout::tagPitch, dragTargetIndex_ / 3, last / 3);
            const auto column = nearest(x - (first.left + first.right) * .5f,
                columnStep, dragTargetIndex_ % 3, 2);
            dragTargetIndex_ = std::min(last, row * 3 + column);
        }
    }
    if (!finish) return true;

    const auto draggedIndex = dragIndex_;
    const auto targetIndex = dragTargetIndex_;
    const bool moved = dragMoved_;
    ComponentHit released;
    const bool sameTag = !moved && ComponentAt(bounds, x, y, released) && released.selected &&
        released.selectedIndex == draggedIndex;
    const bool reorder = moved && dropAllowed_ && draggedIndex != targetIndex;
    dragIndex_ = NoDrag;
    dragMoved_ = dropAllowed_ = false;
    if (GetCapture() == hwnd) ReleaseCapture();
    if (sameTag || reorder) {
        auto next = display_;
        const auto selected = next.expandedWidgets[draggedIndex];
        next.expandedWidgets.erase(next.expandedWidgets.begin() +
            static_cast<std::ptrdiff_t>(draggedIndex));
        if (reorder)
            next.expandedWidgets.insert(next.expandedWidgets.begin() +
                static_cast<std::ptrdiff_t>(targetIndex), selected);
        Commit(next);
    }
    return true;
}

void IslandWidgetsPage::KeepFocusVisible(PageBounds bounds, float& scroll) const {
    const auto selected = display_.expandedWidgets.size();
    const auto available = AvailableWidgets().size();
    const Layout box(bounds, selected, available, language_ == "en");
    float top = box.bottom - 37.f, bottom = box.bottom;
    if (expanded_ && keyboardFocus_ >= 0) {
        const auto index = static_cast<std::size_t>(keyboardFocus_);
        const auto category = selected + available;
        const auto item = index < category
            ? box.Tag(index < selected, index < selected ? index : index - selected)
            : index == category ? box.Category(CategoryIndex())
            : box.Style(index - category - 1, StylesFor(styleWidget_).size());
        top = item.top;
        bottom = item.bottom;
    }
    constexpr float inset = 8.f;
    if (top - scroll < 52.f + inset) scroll = std::max(0.f, top - 52.f - inset);
    else if (bottom - scroll > bounds.height - inset)
        scroll = std::max(0.f, bottom - bounds.height + inset);
}

bool IslandWidgetsPage::Key(HWND hwnd, PageBounds bounds, WPARAM key, float& scroll) {
    if (key == VK_ESCAPE) {
        Cancel(hwnd);
        return true;
    }
    if (!expanded_) {
        const Layout box(bounds, display_.expandedWidgets.size(), AvailableWidgets().size(), language_ == "en");
        if (compactEditor_.Key(hwnd, bounds, box.panels, key, scroll)) {
            keyboard_ = false;
            keyboardFocus_ = -2;
            return true;
        }
        keyboardFocus_ = -1;
        if (key == VK_LEFT || key == VK_RIGHT || key == VK_HOME || key == VK_END)
            SetExpanded(key == VK_RIGHT || key == VK_END);
        else if (key == VK_SPACE || key == VK_RETURN) SetExpanded(true);
        else if (key != VK_TAB && key != VK_UP && key != VK_DOWN) return false;
        keyboard_ = true;
        KeepFocusVisible(bounds, scroll);
        return true;
    }
    const auto widgets = KeyboardWidgets();
    const int tabFocus = -1;
    const int categoryFocus = static_cast<int>(widgets.size());
    const int firstStyle = categoryFocus + 1;
    const int styleCount = static_cast<int>(StylesFor(styleWidget_).size());
    const int controlCount = firstStyle + styleCount;
    if (key == VK_TAB || key == VK_UP || key == VK_DOWN) {
        const bool reverse = key == VK_UP || (key == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000));
        keyboardFocus_ = keyboardFocus_ == -2
            ? (reverse ? controlCount - 1 : tabFocus)
            : reverse ? (keyboardFocus_ == tabFocus ? controlCount - 1 :
                keyboardFocus_ == 0 ? tabFocus : keyboardFocus_ - 1)
                      : (keyboardFocus_ >= controlCount - 1 ? tabFocus : keyboardFocus_ + 1);
        keyboard_ = true;
        KeepFocusVisible(bounds, scroll);
        return true;
    }
    if (key == VK_LEFT || key == VK_RIGHT || key == VK_HOME || key == VK_END) {
        if (keyboardFocus_ == tabFocus || keyboardFocus_ == -2) {
            SetExpanded(key == VK_RIGHT || key == VK_END);
        } else if (keyboardFocus_ < static_cast<int>(display_.expandedWidgets.size())) {
            const auto current = static_cast<std::size_t>(keyboardFocus_);
            const auto target = key == VK_HOME ? 0 :
                key == VK_END ? display_.expandedWidgets.size() - 1 :
                static_cast<std::size_t>(std::clamp(static_cast<int>(current) +
                    (key == VK_LEFT ? -1 : 1), 0,
                    static_cast<int>(display_.expandedWidgets.size()) - 1));
            if (target != current) {
                auto next = display_;
                const auto item = next.expandedWidgets[current];
                next.expandedWidgets.erase(next.expandedWidgets.begin() +
                    static_cast<std::ptrdiff_t>(current));
                next.expandedWidgets.insert(next.expandedWidgets.begin() +
                    static_cast<std::ptrdiff_t>(target), item);
                if (Commit(next)) keyboardFocus_ = static_cast<int>(target);
            }
        } else if (keyboardFocus_ >= categoryFocus) {
            const bool category = keyboardFocus_ == categoryFocus;
            const int current = category ? CategoryIndex() : keyboardFocus_ - firstStyle;
            const int last = (category ? static_cast<int>(IslandController::AvailableWidgetCount()) : styleCount) - 1;
            const int target = key == VK_HOME ? 0 : key == VK_END ? last :
                std::clamp(current + (key == VK_LEFT ? -1 : 1), 0, last);
            if (category) SelectCategory(target);
            else if (ChooseStyle(target, true)) keyboardFocus_ = firstStyle + target;
        }
    } else if (key == VK_SPACE || key == VK_RETURN) {
        if (keyboardFocus_ == tabFocus || keyboardFocus_ == -2) {
            SetExpanded(!expanded_);
        } else if (keyboardFocus_ < static_cast<int>(display_.expandedWidgets.size())) {
            auto next = display_;
            next.expandedWidgets.erase(next.expandedWidgets.begin() + keyboardFocus_);
            Commit(next);
            keyboardFocus_ = std::clamp(keyboardFocus_, tabFocus,
                controlCount - 2);
        } else if (keyboardFocus_ < categoryFocus) {
            const auto index = static_cast<std::size_t>(keyboardFocus_);
            const auto available = AvailableWidgets();
            const auto availableIndex = index - display_.expandedWidgets.size();
            if (availableIndex >= available.size()) return true;
            if (display_.expandedWidgets.size() >= 5) {
                interactionMessage_ = CapacityReached;
                return true;
            }
            auto next = display_;
            next.expandedWidgets.push_back(available[availableIndex]);
            if (Commit(next)) keyboardFocus_ = static_cast<int>(display_.expandedWidgets.size()) - 1;
        } else if (keyboardFocus_ == categoryFocus) {
            keyboardFocus_ = firstStyle + CurrentStyle(styleWidget_);
        } else if (keyboardFocus_ < controlCount) {
            ChooseStyle(keyboardFocus_ - firstStyle);
        }
    } else return false;
    keyboard_ = true;
    KeepFocusVisible(bounds, scroll);
    return true;
}

bool IslandWidgetsPage::HasAnimations(MotionValue::TimePoint now) const {
    if (!animationsEnabled_) return false;
    if (previewTransition_.Active(now)) return true;
    if (!expanded_) return compactEditor_.HasAnimations(now);
    return categoryMotion_.Active(now) ||
        std::any_of(styleGroups_.begin(), styleGroups_.end(),
            [now](const StyleGroup& group) { return group.Active(now); }) ||
        std::any_of(tagMotion_.begin(), tagMotion_.end(),
            [now](const TagMotion& tag) { return tag.Active(now); });
}

void IslandWidgetsPage::SnapAnimations() {
    paintedExpansion_ = expanded_ ? 1.f : 0.f;
    previewTransition_.Snap(paintedExpansion_);
    categoryMotion_ = {};
    styleGroups_ = {};
    tagMotion_ = {};
    compactEditor_.SnapAnimations();
    if (!dragMoved_) floatingWidget_ = NoDrag;
}

void IslandWidgetsPage::SetAnimationsEnabled(bool enabled) {
    animationsEnabled_ = enabled;
    compactEditor_.SetAnimationsEnabled(enabled);
    if (!enabled) SnapAnimations();
}
} // namespace lume::remake
