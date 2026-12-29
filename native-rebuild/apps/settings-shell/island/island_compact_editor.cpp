#include "apps/settings-shell/island/island_compact_editor.h"
#include <algorithm>
#include <cmath>

namespace lume::remake {
namespace {
using labels::Text;
constexpr Text InIsland{L"岛内", L"島內", L"In island"};
constexpr Text CatalogTitle{L"组件", L"元件", L"Widgets"};
constexpr Text CollapsedWidgets{L"收缩态组件", L"收合態元件", L"Collapsed widgets"};
constexpr Text Hint{L"点击标签加入或移出，拖动排序",
    L"點選標籤加入或移出，拖曳排序",
    L"Click to add or remove. Drag to reorder."};
constexpr Text Empty{L"还没有添加组件", L"尚未新增元件", L"No components added"};
constexpr Text All{L"全部", L"全部", L"All"};
constexpr Text Full{L"请先移出一个组件", L"請先移出一個元件", L"Remove a widget before adding another."};
constexpr Text Failed{L"保存失败，已恢复原来的组件设置。",
    L"儲存失敗，已還原原本的元件設定。",
    L"Couldn’t save. Previous settings restored."};
constexpr std::uint64_t CategoryMotionId = 0x636f6d7061637443ull;
constexpr float CardHeight = 91.f, TagHeight = CardHeight, Gap = 10.f;
bool Contains(D2D1_RECT_F r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}
void Sample(MotionValue& motion, float& painted, float target, bool animate,
        MotionValue::TimePoint now, int duration) {
    if (!animate || !motion.Initialized()) motion.Snap(target);
    else if (motion.Target() != target) {
        motion.Snap(painted);
        motion.Retarget(target, now, MotionValue::Duration(duration));
    }
    painted = motion.Value(now);
}
}  // namespace

bool IslandCompactEditor::TagMotion::Active(MotionValue::TimePoint now) const {
    return x.Active(now) || y.Active(now) || lift.Active(now);
}

std::vector<IslandCompactEditor::Widget> IslandCompactEditor::ReadSelection() const {
    const auto value = island_.PreviewDisplay();
    std::vector<Widget> result;
    const auto& allowed = IslandController::AvailableCompactWidgets();
    for (const auto widget : {value.leftWidget, value.rightWidget})
        if (CompactWidgetGroup(widget) >= 0 &&
            std::find(allowed.begin(), allowed.end(), widget) != allowed.end() &&
            std::find(result.begin(), result.end(), widget) == result.end())
            result.push_back(widget);
    return result;
}

void IslandCompactEditor::Refresh(std::string_view language) {
    if (Dragging()) return;
    if (language_ != language) {
        ReleaseGraphics();
        language_ = language;
    }
    const auto next = ReadSelection();
    if (next != selected_) {
        selected_ = next;
        tagMotion_ = {};
        floatingId_ = -1;
        error_ = labels::Empty;
    }
}

const std::vector<IslandCompactEditor::Widget>& IslandCompactEditor::Catalog() const {
    return IslandController::AvailableCompactWidgets();
}

void IslandCompactEditor::InvalidateWeather() {
    for (const auto widget : Catalog())
        if (dynamic_island::WeatherCompactWidget(widget))
            thumbnails_[static_cast<std::size_t>(widget)] = {};
}

IslandCompactEditor::Layout IslandCompactEditor::Measure(PageBounds b, float top) const {
    Layout box{};
    box.width = std::min(840.f, b.right - b.left);
    box.left = (b.left + b.right - box.width) * .5f;
    box.right = box.left + box.width;
    box.columns = std::clamp(static_cast<int>((box.width + Gap) / 128.f), 2, 6);
    const float cardWidth = (box.width - Gap * static_cast<float>(box.columns - 1)) /
        static_cast<float>(box.columns);
    const float panelTop = top + 31.f;
    box.panel = D2D1::RectF(box.left, panelTop, box.right,
        panelTop + (selected_.empty() ? 75.f : TagHeight + 41.f));
    const float tagWidth = std::min(cardWidth, (box.width - 34.f) * .5f);
    const float tagTop = panelTop + 31.f;
    if (selected_.size() == 1)
        box.tags[0] = D2D1::RectF((box.left + box.right - tagWidth) * .5f,
            tagTop, (box.left + box.right + tagWidth) * .5f, tagTop + TagHeight);
    else {
        box.tags[0] = D2D1::RectF(box.left + 12.f, tagTop,
            box.left + 12.f + tagWidth, tagTop + TagHeight);
        box.tags[1] = D2D1::RectF(box.right - 12.f - tagWidth, tagTop,
            box.right - 12.f, tagTop + TagHeight);
    }
    box.filter = D2D1::RectF(box.left, box.panel.bottom + 46.f,
        box.right, box.panel.bottom + 80.f);
    const auto& catalog = Catalog();
    float next = box.filter.bottom + 13.f;
    for (int group = 0; group < 3; ++group) {
        if (category_ && category_ != group + 1) continue;
        const auto count = static_cast<std::size_t>(std::count_if(catalog.begin(), catalog.end(),
            [group](Widget widget) { return CompactWidgetGroup(widget) == group; }));
        if (!count) continue;
        box.sections.push_back({group, next, count});
        next += 29.f;
        std::size_t index = 0;
        for (const auto widget : catalog) {
            if (CompactWidgetGroup(widget) != group) continue;
            const float x = box.left + static_cast<float>(index % box.columns) * (cardWidth + Gap);
            const float y = next + static_cast<float>(index / box.columns) * (CardHeight + 8.f);
            box.cards.push_back({widget, D2D1::RectF(x, y, x + cardWidth, y + CardHeight)});
            ++index;
        }
        next += static_cast<float>((count + box.columns - 1) / box.columns) *
            (CardHeight + 8.f) + 9.f;
    }
    box.bottom = next + 10.f;
    return box;
}

float IslandCompactEditor::Bottom(PageBounds b, float top) const {
    return Measure(b, top).bottom;
}

D2D1_RECT_F IslandCompactEditor::VisibleTag(const Layout& box, int index) const {
    const auto& motion = tagMotion_[static_cast<std::size_t>(selected_[index])];
    const auto base = box.tags[index];
    if (!motion.x.Initialized()) return base;
    return D2D1::RectF(motion.paintedX, motion.paintedY - motion.elevation * 3.f,
        motion.paintedX + base.right - base.left,
        motion.paintedY - motion.elevation * 3.f + TagHeight);
}

void IslandCompactEditor::PaintThumbnail(SettingsCanvas& canvas, Widget widget, D2D1_RECT_F clip) {
    auto& thumbnail = thumbnails_[static_cast<std::size_t>(widget)];
    if (!thumbnail.attempted) {
        thumbnail.attempted = true;
        const auto frame = island_.PreviewCompactWidget(widget);
        if (frame.width && frame.height && !frame.pixels.pixels.empty()) {
            const auto properties = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            canvas.target->CreateBitmap(D2D1::SizeU(frame.width, frame.height),
                frame.pixels.pixels.data(), frame.width * 4, properties,
                thumbnail.image.GetAddressOf());
        }
    }
    if (!thumbnail.image) return;
    const auto size = thumbnail.image->GetSize();
    // The snapshot includes the full capsule. Fit its height so the native
    // readout stays legible, then clip the outer shoulders to the card.
    const float scale = (clip.bottom - clip.top) / size.height;
    const float centerX = (clip.left + clip.right) * .5f;
    const float centerY = (clip.top + clip.bottom) * .5f;
    const auto image = D2D1::RectF(centerX - size.width * scale * .5f,
        centerY - size.height * scale * .5f, centerX + size.width * scale * .5f,
        centerY + size.height * scale * .5f);
    ComPtr<ID2D1Factory> factory;
    canvas.target->GetFactory(factory.GetAddressOf());
    ComPtr<ID2D1RoundedRectangleGeometry> mask;
    const float radius = (clip.bottom - clip.top) * .5f;
    const auto shape = D2D1::RoundedRect(clip, radius, radius);
    if (FAILED(factory->CreateRoundedRectangleGeometry(shape, mask.GetAddressOf()))) return;
    const auto layer = D2D1::LayerParameters(clip, mask.Get());
    canvas.target->PushLayer(layer, nullptr);
    canvas.target->DrawBitmap(thumbnail.image.Get(), image);
    canvas.target->PopLayer();
}

void IslandCompactEditor::PaintCard(SettingsCanvas& canvas, Widget widget, D2D1_RECT_F r, bool selected) {
    const float width = std::min(118.f, r.right - r.left - 10.f);
    const float x = (r.left + r.right - width) * .5f;
    const float y = r.top + 8.f;
    const auto preview = D2D1::RectF(x, y, x + width, y + 37.f);
    canvas.FillRoundRect(preview.left, preview.top, preview.right, preview.bottom,
        18.5f, D2D1::ColorF(0x000000));
    PaintThumbnail(canvas, widget, preview);
    if (selected)
        canvas.DrawRoundRect(preview.left, preview.top, preview.right, preview.bottom,
            18.5f, Palette{}.selected, 2.3f);
    canvas.Text(CompactWidgetName(widget).For(language_), canvas.noteCentered.Get(),
        r.left + 3.f, y + 41.f, r.right - 3.f, r.bottom - 3.f, Palette{}.text);
}

void IslandCompactEditor::PaintTag(SettingsCanvas& canvas, const Layout& box, int index, bool focused) {
    const auto tag = VisibleTag(box, index);
    const auto& motion = tagMotion_[static_cast<std::size_t>(selected_[index])];
    const float lift = motion.elevation, grow = lift * 2.f;
    const Palette palette;
    if (lift > 0.f)
        for (int n = 5; n >= 1; --n) {
            const float spread = grow + static_cast<float>(n);
            canvas.FillRoundRect(tag.left - spread, tag.top + 4.f - spread,
                tag.right + spread, tag.bottom + 4.f + spread, 11.f + spread,
                D2D1::ColorF(0x16386F, .012f * static_cast<float>(6 - n) * lift));
        }
    if (lift > 0.f)
        canvas.FillRoundRect(tag.left - grow, tag.top - lift, tag.right + grow,
            tag.bottom + lift, 11.f + lift, palette.white);
    if (focused || lift > 0.f)
        canvas.DrawRoundRect(tag.left - grow, tag.top - lift, tag.right + grow,
            tag.bottom + lift, 11.f + lift, palette.selected, focused ? 1.7f : 1.f);
    PaintCard(canvas, selected_[index], tag);
}

void IslandCompactEditor::Paint(SettingsCanvas& canvas, PageBounds b, float top, bool focused) {
    const auto box = Measure(b, top);
    const Palette palette;
    for (float x : {box.left + 4.f, box.left + 11.f})
        for (float y : {top + 5.f, top + 12.f})
            canvas.DrawRoundRect(x, y, x + 4.5f, y + 4.5f, 1.f, palette.secondary, 1.15f);
    const float split = box.left + (language_ == "en" ? 166.f : 122.f);
    canvas.Text(CollapsedWidgets.For(language_), canvas.semibold.Get(),
        box.left + 24.f, top, split - 4.f, top + 22.f, palette.text);
    const auto alignment = canvas.noteCentered->GetTextAlignment();
    canvas.noteCentered->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    canvas.Text(Hint.For(language_), canvas.noteCentered.Get(),
        split, top, box.right - 3.f, top + 22.f, palette.secondary);
    canvas.noteCentered->SetTextAlignment(alignment);

    canvas.FillRoundRect(box.panel.left, box.panel.top, box.panel.right, box.panel.bottom,
        12.f, palette.card);
    const auto heading = std::wstring(InIsland.For(language_)) + L"  " + std::to_wstring(selected_.size());
    const float panelTop = box.panel.top;
    canvas.FillRoundRect(box.left + 11.f, panelTop + 13.f, box.left + 30.f, panelTop + 19.f,
        3.f, palette.text);
    canvas.Text(heading.c_str(), canvas.body.Get(), box.left + 37.f, panelTop + 3.f,
        box.right - 8.f, panelTop + 28.f, palette.secondary);
    if (selected_.empty())
        canvas.Text(Empty.For(language_), canvas.noteCentered.Get(), box.left + 10.f, panelTop + 30.f,
            box.right - 10.f, box.panel.bottom - 10.f, palette.secondary);

    const auto now = MotionValue::Clock::now();
    int floating = -1;
    for (int i = 0; i < static_cast<int>(selected_.size()); ++i) {
        const auto id = static_cast<std::size_t>(selected_[i]);
        auto& motion = tagMotion_[id];
        int slot = i;
        if (moved_ && dropAllowed_ && selected_.size() == 2 && dragTarget_ != dragIndex_)
            slot = i == dragIndex_ ? dragTarget_ : dragIndex_;
        const bool held = i == dragIndex_ && moved_;
        const auto target = box.tags[slot];
        Sample(motion.x, motion.paintedX, held ? dragX_ : target.left,
            animationsEnabled_ && !held, now, 170);
        Sample(motion.y, motion.paintedY, held ? dragY_ : target.top,
            animationsEnabled_ && !held, now, 170);
        Sample(motion.lift, motion.elevation, held ? 1.f : 0.f, animationsEnabled_, now,
            held ? 100 : 190);
        if (static_cast<int>(id) == floatingId_) {
            if (i == dragIndex_ || motion.Active(now)) floating = i;
            else floatingId_ = -1;
        }
    }
    if (moved_ && dropAllowed_) {
        const auto landing = box.tags[dragTarget_];
        canvas.FillRoundRect(landing.left, landing.top, landing.right, landing.bottom,
            11.f, D2D1::ColorF(0x3478F6, .08f));
        canvas.DrawRoundRect(landing.left, landing.top, landing.right, landing.bottom,
            11.f, D2D1::ColorF(0x3478F6, .45f), 1.4f);
    }
    for (int i = 0; i < static_cast<int>(selected_.size()); ++i)
        if (i != floating) PaintTag(canvas, box, i, focused && keyboard_ && focus_ == i);
    if (floating >= 0) PaintTag(canvas, box, floating, focused && keyboard_ && focus_ == floating);

    const auto count = std::wstring(CatalogTitle.For(language_)) + L"  " + std::to_wstring(Catalog().size());
    canvas.DrawRoundRect(box.left + 11.f, box.panel.bottom + 25.f,
        box.left + 30.f, box.panel.bottom + 31.f, 3.f, palette.tertiary, 1.2f);
    canvas.Text(count.c_str(), canvas.body.Get(), box.left + 37.f, box.panel.bottom + 15.f,
        box.right, box.panel.bottom + 39.f, palette.secondary);
    canvas.Segmented(box.filter.left, box.filter.top, box.filter.right, box.filter.bottom,
        {All.For(language_), CompactGroupTitle(0).For(language_), CompactGroupTitle(1).For(language_),
            CompactGroupTitle(2).For(language_)}, category_,
        focused && keyboard_ && focus_ == static_cast<int>(selected_.size()), CategoryMotionId);
    for (const auto& section : box.sections) {
        const auto title = std::wstring(CompactGroupTitle(section.group).For(language_)) +
            L"  " + std::to_wstring(section.count);
        canvas.Text(title.c_str(), canvas.body.Get(), box.left + 3.f, section.top,
            box.right, section.top + 22.f, palette.secondary);
    }
    for (std::size_t i = 0; i < box.cards.size(); ++i) {
        const auto& card = box.cards[i];
        const auto r = card.bounds;
        if (r.bottom - b.scroll < 52.f || r.top - b.scroll > b.height) continue;
        const bool hasFocus = focused && keyboard_ &&
            focus_ == static_cast<int>(selected_.size() + 1 + i);
        if (hasFocus) canvas.DrawRoundRect(r.left, r.top, r.right, r.bottom, 11.f, palette.selected, 1.5f);
        const bool selected = std::find(selected_.begin(), selected_.end(), card.widget) != selected_.end();
        PaintCard(canvas, card.widget, r, selected);
    }
}

int IslandCompactEditor::SelectionAt(const Layout& box, float x, float y) const {
    int hit = -1;
    for (int i = 0; i < static_cast<int>(selected_.size()); ++i)
        if (Contains(VisibleTag(box, i), x, y)) {
            if (static_cast<int>(selected_[i]) == floatingId_) return i;
            hit = i;
        }
    return hit;
}

int IslandCompactEditor::CardAt(const Layout& box, float x, float y) const {
    for (int i = 0; i < static_cast<int>(box.cards.size()); ++i)
        if (Contains(box.cards[i].bounds, x, y)) return i;
    return -1;
}

bool IslandCompactEditor::Hit(PageBounds b, float top, float x, float y) const {
    if (y < 52.f || y >= b.height) return false;
    const auto box = Measure(b, top);
    y += b.scroll;
    return Contains(box.filter, x, y) || SelectionAt(box, x, y) >= 0 || CardAt(box, x, y) >= 0;
}

bool IslandCompactEditor::Commit(std::vector<Widget> next) {
    if (next == selected_) { error_ = labels::Empty; return true; }
    auto display = island_.Display();
    display.leftWidget = next.empty() ? Widget::None : next[0];
    display.rightWidget = next.size() < 2 ? Widget::None : next[1];
    if (!island_.SetDisplay(display)) {
        selected_ = ReadSelection();
        error_ = Failed;
        return false;
    }
    const bool countChanged = next.size() != selected_.size();
    selected_ = ReadSelection();
    if (countChanged) { tagMotion_ = {}; floatingId_ = -1; }
    error_ = labels::Empty;
    return true;
}

bool IslandCompactEditor::Activate(Widget widget) {
    auto next = selected_;
    const auto found = std::find(next.begin(), next.end(), widget);
    if (found != next.end()) next.erase(found);
    else if (next.size() < 2) next.push_back(widget);
    else { error_ = Full; return false; }
    return Commit(std::move(next));
}

void IslandCompactEditor::ActivateCard(const Layout& box, int index) {
    if (index < 0 || index >= static_cast<int>(box.cards.size())) return;
    Activate(box.cards[index].widget);
    // Island slots precede the filter and catalog in the focus order.
    focus_ = static_cast<int>(selected_.size()) + 1 + index;
}

bool IslandCompactEditor::Click(HWND hwnd, PageBounds b, float top, float x, float y) {
    if (!Hit(b, top, x, y)) return false;
    keyboard_ = false;
    error_ = labels::Empty;
    const auto box = Measure(b, top);
    y += b.scroll;
    if (Contains(box.filter, x, y)) {
        category_ = std::clamp(static_cast<int>((x - box.filter.left) * 4.f / box.width), 0, 3);
        focus_ = static_cast<int>(selected_.size());
        return true;
    }
    const int selected = SelectionAt(box, x, y);
    if (selected >= 0) {
        focus_ = selected;
        dragIndex_ = dragTarget_ = selected;
        startX_ = x; startY_ = y;
        const auto tag = VisibleTag(box, selected);
        auto& motion = tagMotion_[static_cast<std::size_t>(selected_[selected])];
        grabX_ = x - tag.left;
        grabY_ = y - tag.top - 3.f * motion.elevation;
        moved_ = dropAllowed_ = false;
        SetCapture(hwnd);
        if (GetCapture() != hwnd) dragIndex_ = -1;
        else if (motion.x.Initialized()) {
            motion.x.Snap(motion.paintedX);
            motion.y.Snap(motion.paintedY);
            motion.lift.Snap(motion.elevation);
        }
        return true;
    }
    ActivateCard(box, CardAt(box, x, y));
    return true;
}

bool IslandCompactEditor::Drag(HWND hwnd, PageBounds b, float top, float x, float y, bool finish) {
    if (!Dragging()) return false;
    const auto box = Measure(b, top);
    const float contentY = y + b.scroll;
    if (std::abs(x - startX_) >= 4.f || std::abs(contentY - startY_) >= 4.f) moved_ = true;
    if (moved_) {
        floatingId_ = static_cast<int>(selected_[dragIndex_]);
        const auto tag = box.tags[dragIndex_];
        dragX_ = std::clamp(x - grabX_, box.left - 4.f, box.right - (tag.right - tag.left) + 4.f);
        dragY_ = std::clamp(contentY - grabY_, box.tags[0].top - 4.f, box.tags[0].top + 7.f);
        dropAllowed_ = y >= 52.f && y < b.height && x >= box.left && x <= box.right &&
            contentY >= box.tags[0].top - 7.f && contentY <= box.panel.bottom - 3.f;
        if (dropAllowed_ && selected_.size() == 2) {
            const float center = (box.left + box.right) * .5f;
            if (dragTarget_ == 0 && x > center + 5.f) dragTarget_ = 1;
            else if (dragTarget_ == 1 && x < center - 5.f) dragTarget_ = 0;
        }
    }
    if (!finish) return true;
    const int source = dragIndex_, destination = dragTarget_;
    const bool remove = !moved_ && SelectionAt(box, x, contentY) == source &&
        y >= 52.f && y < b.height;
    const bool swap = moved_ && dropAllowed_ && source != destination;
    dragIndex_ = -1;
    moved_ = dropAllowed_ = false;
    if (GetCapture() == hwnd) ReleaseCapture();
    if (remove) Activate(selected_[source]);
    else if (swap) {
        auto next = selected_;
        std::swap(next[source], next[destination]);
        if (Commit(std::move(next))) focus_ = destination;
    }
    return true;
}

void IslandCompactEditor::Cancel(HWND hwnd) {
    if (!Dragging()) return;
    dragIndex_ = -1;
    moved_ = dropAllowed_ = false;
    if (GetCapture() == hwnd) ReleaseCapture();
}

void IslandCompactEditor::KeepFocusVisible(const Layout& box, PageBounds b, float& scroll) const {
    if (focus_ < 0) return;
    D2D1_RECT_F item{};
    const int count = static_cast<int>(selected_.size());
    if (focus_ < count) item = box.tags[focus_];
    else if (focus_ == count) item = box.filter;
    else {
        const int index = focus_ - count - 1;
        if (index < 0 || index >= static_cast<int>(box.cards.size())) return;
        item = box.cards[index].bounds;
    }
    if (item.top - scroll < 60.f) scroll = std::max(0.f, item.top - 60.f);
    else if (item.bottom - scroll > b.height - 8.f)
        scroll = std::max(0.f, item.bottom - b.height + 8.f);
}

bool IslandCompactEditor::Key(HWND hwnd, PageBounds b, float top, WPARAM key, float& scroll) {
    if (key == VK_ESCAPE) { Cancel(hwnd); return true; }
    auto box = Measure(b, top);
    int selectedCount = static_cast<int>(selected_.size());
    const int controls = selectedCount + 1 + static_cast<int>(box.cards.size());
    focus_ = std::clamp(focus_, -1, controls - 1);
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool navigation = key == VK_TAB || key == VK_UP || key == VK_DOWN;
    if (navigation) {
        const bool reverse = key == VK_UP || (key == VK_TAB && shift);
        if (focus_ == -1) {
            if (reverse) return false;
            focus_ = 0;
        } else if (reverse) {
            if (focus_ == 0) { focus_ = -1; keyboard_ = false; return false; }
            if (key == VK_UP && focus_ > selectedCount + box.columns)
                focus_ -= box.columns;
            else --focus_;
        } else {
            if (key == VK_DOWN && focus_ > selectedCount)
                focus_ = std::min(controls - 1, focus_ + box.columns);
            else ++focus_;
            if (focus_ >= controls) { focus_ = -1; keyboard_ = false; return false; }
        }
    } else {
        if (focus_ < 0) return false;
        if (key == VK_LEFT || key == VK_RIGHT || key == VK_HOME || key == VK_END) {
            const bool toRight = key == VK_RIGHT || key == VK_END;
            if (focus_ < selectedCount) {
                const int target = toRight ? selectedCount - 1 : 0;
                if (shift && target != focus_) {
                    auto next = selected_;
                    std::swap(next[focus_], next[target]);
                    Commit(std::move(next));
                }
                focus_ = target;
            } else if (focus_ == selectedCount) {
                category_ = key == VK_HOME ? 0 : key == VK_END ? 3 :
                    std::clamp(category_ + (toRight ? 1 : -1), 0, 3);
            } else focus_ = key == VK_HOME ? selectedCount + 1 :
                key == VK_END ? controls - 1 : std::clamp(focus_ + (toRight ? 1 : -1),
                    selectedCount + 1, controls - 1);
        } else if (key == VK_DELETE && focus_ < selectedCount) {
            Activate(selected_[focus_]);
            focus_ = std::min(focus_, static_cast<int>(selected_.size()));
        } else if (key == VK_SPACE || key == VK_RETURN) {
            if (focus_ < selectedCount) {
                Activate(selected_[focus_]);
                focus_ = std::min(focus_, static_cast<int>(selected_.size()));
            } else if (focus_ == selectedCount) {
                if (!box.cards.empty()) ++focus_;
            } else ActivateCard(box, focus_ - selectedCount - 1);
        } else return false;
    }
    keyboard_ = true;
    box = Measure(b, top);
    KeepFocusVisible(box, b, scroll);
    return true;
}

void IslandCompactEditor::ReleaseGraphics() {
    thumbnails_ = {};
    tagMotion_ = {};
    floatingId_ = -1;
    focus_ = -1;
    keyboard_ = false;
    error_ = labels::Empty;
}

void IslandCompactEditor::SnapAnimations() {
    for (auto& tag : tagMotion_) {
        if (tag.x.Initialized()) { tag.paintedX = tag.x.Target(); tag.x.Snap(tag.paintedX); }
        if (tag.y.Initialized()) { tag.paintedY = tag.y.Target(); tag.y.Snap(tag.paintedY); }
        tag.elevation = moved_ ? tag.elevation : 0.f;
        tag.lift.Snap(tag.elevation);
    }
    if (!moved_) floatingId_ = -1;
}

void IslandCompactEditor::SetAnimationsEnabled(bool enabled) {
    animationsEnabled_ = enabled;
    if (!enabled) SnapAnimations();
}

bool IslandCompactEditor::HasAnimations(MotionValue::TimePoint now) const {
    return animationsEnabled_ && std::any_of(tagMotion_.begin(), tagMotion_.end(),
        [now](const TagMotion& tag) { return tag.Active(now); });
}
}  // namespace lume::remake
