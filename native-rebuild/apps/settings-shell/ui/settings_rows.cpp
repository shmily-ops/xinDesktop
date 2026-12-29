#include "apps/settings-shell/ui/settings_rows.h"
#include "apps/settings-shell/ui/choice_menu.h"
#include <algorithm>
#include <cmath>
#include <commdlg.h>

namespace lume::remake {
namespace {
constexpr float HeadingHeight = 25, GroupGap = 16, RowHeight = 37.5f;
constexpr float Toolbar = 52;

// The reset link lives in the existing heading band, outside the settings card.
D2D1_RECT_F ResetBounds(float right, float heading, std::string_view language) {
    const float labelWidth = language == "en" ? 28.f : 22.f;
    return D2D1::RectF(right - labelWidth - 32, heading - 3, right - 3, heading + 21);
}

std::uint64_t ToggleId(labels::Text label) {
    std::uint64_t hash = 14695981039346656037ull;
    for (const wchar_t* ch = label.english; *ch; ++ch) {
        hash ^= static_cast<std::uint64_t>(*ch);
        hash *= 1099511628211ull;
    }
    return hash ? hash : 1;
}

struct Track {
    float left, right;
    explicit Track(PageBounds b, bool wideReadout = false) {
        right = b.right - (wideReadout ? 76 : 50);
        left = std::max(b.left + 172, right - std::min(240.f, (b.right - b.left) / 2));
    }
    float Fraction(float x) const { return std::clamp((x - left) / (right - left), 0.f, 1.f); }
};

std::wstring TwoDigits(int value) {
    return (value<10 ? L"0" : L"") + std::to_wstring(value);
}

constexpr int Units[] = {3600, 60, 1};
constexpr labels::Text IntervalUnits[] = {
    {L"小时", L"小時", L"hr"}, {L"分钟", L"分鐘", L"min"}, {L"秒", L"秒", L"sec"}
};

struct IntervalLayout {
    float left, pitch, field;
    explicit IntervalLayout(PageBounds b) {
        pitch = std::clamp((b.right - b.left - 106.f) / 3.f, 57.f, 78.f);
        field = pitch - 36.f;
        left = b.right - 3.f * pitch - 4.f;
    }
    int Part(float x) const { return std::clamp(static_cast<int>((x - left) / pitch), 0, 2); }
};

std::wstring Decimal(int value, int decimals) {
    std::wstring digits = std::to_wstring(std::abs(value));
    if (decimals > 0) {
        const auto places = static_cast<std::size_t>(decimals);
        if (digits.size() <= places) digits.insert(0, places + 1 - digits.size(), L'0');
        digits.insert(digits.size() - places, 1, L'.');
    }
    return value < 0 ? L"-" + digits : digits;
}

void PopupBadge(SettingsCanvas& c, float x, float y) {
    c.FillEllipse(x, y, 10, 10, D2D1::ColorF(0x000000, .06f));
    c.SetBrush(Palette{}.text);
    for (float sign : {-1.f, 1.f}) {
        for (float side : {-1.f, 1.f}) {
            c.target->DrawLine({x + side * 3.f, y + sign * 1.5f}, {x, y + sign * 4.5f}, c.brush.Get(), 1.25f);
        }
    }
}
}

void PaintGroupHeading(SettingsCanvas& c, labels::Text title, float left, float right, float top,
                       std::string_view language, bool showReset, bool focused, bool enabled) {
    const Palette p;
    const auto bounds = ResetBounds(right, top, language);
    c.Text(title.For(language), c.semibold.Get(), left, top,
        showReset ? bounds.left - 4 : right - 10, top + 18, p.text);
    if (!showReset) return;
    const auto ink = !enabled ? p.divider : focused ? p.selected : p.tertiary;
    c.DrawResetIcon(bounds.left + 11, top + 9, ink);
    c.Text(labels::ResetGroup.For(language), c.noteCentered.Get(), bounds.left + 18, top, right - 6, top + 18, ink);
    if (focused)
        c.DrawRoundRect(bounds.left, bounds.top, bounds.right, bounds.bottom, 6, p.selected, 1.5f);
}

bool HitGroupReset(float right, float top, std::string_view language, float x, float y) {
    const auto rect = ResetBounds(right, top, language);
    return x >= rect.left && x <= rect.right && y >= rect.top && y < rect.bottom;
}

void SettingsRows::Clear() {
    ++generation_;
    intervalPart_ = -1;
    needsRefresh_ = false;
    sections_.clear();
    rows_.clear();
}

void SettingsRows::Group(labels::Text title, std::function<bool()> reset) {
    sections_.push_back({rows_.size(), title, std::move(reset)});
}

void SettingsRows::SetFirstHeading(float top) {
    if (top == firstHeading_) return;
    for (auto& row : rows_) row.top += top - firstHeading_;
    firstHeading_ = top;
}

bool SettingsRows::AtTabBoundary(bool reverse) const {
    if (focus_ < 0) return true;
    if (reverse) return focus_ == 0 && (focusReset_ || !ResetBefore(0));
    return !focusReset_ && focus_ + 1 == static_cast<int>(rows_.size());
}

float SettingsRows::Bottom() const {
    return rows_.empty() ? firstHeading_ : rows_.back().top + rows_.back().height;
}

D2D1_RECT_F SettingsRows::GuideTarget(PageBounds b, GuideAnchor anchor) const {
    if (anchor.group >= sections_.size()) return {};
    const auto first = sections_[anchor.group].first + anchor.row;
    const auto end = anchor.group + 1 < sections_.size() ? sections_[anchor.group + 1].first : rows_.size();
    if (first >= end || !anchor.count) return {};
    const auto& last = rows_[std::min(first + anchor.count, end) - 1];
    return D2D1::RectF(b.left, rows_[first].top - b.scroll, b.right, last.top + last.height - b.scroll);
}

float SettingsRows::NextTop() const {
    if (sections_.empty() || sections_.back().first != rows_.size()) return Bottom();
    return Bottom() + (rows_.empty() ? 0.f : GroupGap) + HeadingHeight;
}

void SettingsRows::Switch(labels::Text label, bool on, Commit commit, labels::Text note, bool twoLines) {
    const float height = !*note.simplified ? RowHeight : twoLines ? 67.f : 54.f;
    rows_.push_back({Kind::Switch, NextTop(), height, label, on, std::move(commit), note});
}

void SettingsRows::Choice(labels::Text label, std::vector<std::wstring> options, int index, Commit commit) {
    Row row{Kind::Choice, NextTop(), RowHeight, label, index, std::move(commit)};
    row.options = std::move(options);
    rows_.push_back(std::move(row));
}

void SettingsRows::Action(labels::Text label, Commit commit) {
    rows_.push_back({Kind::Action, NextTop(), RowHeight, label, 0, std::move(commit)});
}

void SettingsRows::Disclosure(labels::Text label, std::function<void()> open) {
    Row row{Kind::Disclosure, NextTop(), RowHeight, label, 0, {}};
    row.open = std::move(open);
    rows_.push_back(std::move(row));
}

void SettingsRows::MultiChoice(labels::Text label, labels::Text hint, std::vector<std::wstring> options,
                               int mask, Commit commit) {
    Row row{Kind::MultiChoice, NextTop(), RowHeight, label, mask, std::move(commit)};
    row.options=std::move(options);
    row.detail=hint;
    rows_.push_back(std::move(row));
}

void SettingsRows::Time(labels::Text label, int minutes, Commit commit) {
    rows_.push_back({Kind::Time, NextTop(), RowHeight, label, minutes, std::move(commit)});
}

void SettingsRows::Interval(labels::Text label, int seconds, Commit commit) {
    rows_.push_back({Kind::Interval, NextTop(), RowHeight, label, seconds, std::move(commit)});
}

void SettingsRows::FocusInterval(int index, int part) {
    if (intervalPart_ < 0 || focus_ != index) draft_ = rows_[index].value;
    focus_ = index;
    focusReset_ = false;
    intervalPart_ = part;
    digits_ = 0;
}

void SettingsRows::CommitInterval() {
    if (intervalPart_ < 0) return;
    intervalPart_ = -1;
    const int value = std::max(1, draft_);
    if (value != rows_[focus_].value) Apply(focus_, value);
}

bool SettingsRows::IntervalKey(WPARAM key) {
    if (key == VK_RETURN || key == VK_SPACE) {
        CommitInterval();
        return true;
    }
    if (key == VK_LEFT || key == VK_RIGHT || key == VK_TAB) {
        const bool reverse = key == VK_LEFT || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
        const int part = intervalPart_ + (reverse ? -1 : 1);
        if (key == VK_TAB && (part < 0 || part > 2)) {
            CommitInterval();
            return false; // Continue normal row traversal.
        }
        FocusInterval(focus_, std::clamp(part, 0, 2));
        return true;
    }
    const int unit = Units[intervalPart_];
    const int limit = intervalPart_ == 0 ? 23 : 59;
    const int current = draft_ / unit % 60;
    int next = current;
    if (GetKeyState(VK_CONTROL) < 0) {
        if (key != 'A') return false;
        digits_ = 0;
    } else if ((key >= '0' && key <= '9') || (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)) {
        const int digit = static_cast<int>(key) - (key >= VK_NUMPAD0 ? VK_NUMPAD0 : '0');
        next = digits_ == 1 ? current * 10 + digit : digit;
        digits_ = digits_ == 1 ? 2 : 1;
    } else if (key == VK_BACK || key == VK_DELETE) {
        next = key == VK_BACK && digits_ == 2 ? current / 10 : 0;
        digits_ = key == VK_BACK && digits_ == 2 ? 1 : -1;
    } else if (key == VK_UP || key == VK_DOWN || key == VK_HOME || key == VK_END) {
        next = key == VK_HOME ? 0 : key == VK_END ? limit : current + (key == VK_UP ? 1 : -1);
        digits_ = 0;
    } else return false;
    draft_ += (std::clamp(next, 0, limit) - current) * unit;
    return true;
}

void SettingsRows::NumericInput(labels::Text label, int value, std::function<void(float)> open) {
    Row row{Kind::NumericInput, NextTop(), RowHeight, label, value, {}};
    row.open = [open = std::move(open), center = row.top + row.height / 2] { open(center); };
    rows_.push_back(std::move(row));
}

void SettingsRows::Editable(labels::Text label, labels::Text value, std::function<void(float)> open) {
    Row row{Kind::Editable, NextTop(), RowHeight, label, 0, {}};
    row.detail = value;
    row.open = [open = std::move(open), center = row.top + row.height / 2] { open(center); };
    rows_.push_back(std::move(row));
}

void SettingsRows::Color(labels::Text label, int rgb, Commit commit) {
    rows_.push_back({Kind::Color, NextTop(), RowHeight, label, rgb, std::move(commit)});
}

void SettingsRows::Number(labels::Text label, int min, int max, int value, int decimals,
                          Commit commit, std::function<void(int)> preview) {
    Slider(label, labels::Empty, labels::Empty, min, max, 1, value, std::move(commit));
    rows_.back().decimals = decimals;
    rows_.back().preview = std::move(preview);
}

void SettingsRows::Slider(labels::Text label, labels::Text low, labels::Text high, int min, int max,
                          int step, int value, Commit commit, Readout readout) {
    Row row{Kind::Slider, NextTop(), RowHeight, label, value, std::move(commit)};
    row.low = low;
    row.high = high;
    row.min = min;
    row.max = max;
    row.step = step;
    row.readout = readout;
    rows_.push_back(std::move(row));
}

void SettingsRows::Paint(SettingsCanvas& c, PageBounds b, std::string_view language, bool hasFocus) const {
    menuLanguage_ = language;
    const Palette p;
    const float l = b.left, r = b.right;
    const auto secondary = D2D1::ColorF(0x000000, 0.50f);
    for (std::size_t i = 0; i < sections_.size(); ++i) {
        const auto& section = sections_[i];
        const auto end = i + 1 < sections_.size() ? sections_[i + 1].first : rows_.size();
        if (section.first == end) continue;
        const float top = rows_[section.first].top, heading = top - HeadingHeight;
        const float bottom = rows_[end - 1].top + rows_[end - 1].height;
        if (bottom < b.scroll + Toolbar || heading > b.height + b.scroll) continue;
        PaintGroupHeading(c, section.title, l + 10, r, heading, language, !!section.reset,
            hasFocus && focusReset_ && focus_ == static_cast<int>(section.first));
        c.FillRoundRect(l, top, r, bottom, 11, D2D1::ColorF(0xF7F7F7));
        for (auto j = section.first + 1; j < end; ++j) c.Divider(l, rows_[j].top, r);
    }
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const auto& row = rows_[i];
        const float top = row.top, bottom = top + row.height, cy = (top + bottom) / 2;
        if (bottom < b.scroll + Toolbar || top > b.height + b.scroll) continue;
        const bool note = *row.note.simplified != 0;
        const float labelRight = row.kind == Kind::Slider ? Track(b, row.decimals >= 0 || row.readout).left - 12 :
            row.kind == Kind::Interval ? IntervalLayout(b).left - 6 :
            row.kind == Kind::Disclosure ? r - 32 : r - 60;
        c.Text(row.label.For(language), c.body.Get(), l + 10, note ? top + 8 : top, labelRight,
            note ? top + 29 : bottom, row.kind == Kind::Action ? p.selected : p.text);
        if (note) c.Text(row.note.For(language), c.note.Get(), l + 10, top + 28, r - 60, bottom - 1, secondary);
        if (row.kind == Kind::Time) {
            for (int part : {0,1}) {
                const float x = r-91+part*55.f;
                c.FillRoundRect(x-23,cy-13,x+23,cy+13,7,D2D1::ColorF(0xE8E8EC));
                c.Text(TwoDigits(part ? row.value%60 : row.value/60).c_str(),c.centered.Get(),x-22,top,x+7,bottom,p.text);
                PopupBadge(c,x+12,cy);
            }
            c.Text(L":",c.centered.Get(),r-69,top,r-58,bottom,p.secondary);
        } else if (row.kind == Kind::Interval) {
            const IntervalLayout layout(b);
            const bool editing = focus_ == i && intervalPart_ >= 0;
            for (int part : {0, 1, 2}) {
                const float x = layout.left + part * layout.pitch;
                const float right = x + layout.field;
                const bool active = editing && hasFocus && intervalPart_ == part;
                const int value = (editing ? draft_ : row.value) / Units[part] % 60;
                const auto text = active && digits_ < 0 ? std::wstring{} :
                    active && digits_ == 1 ? std::to_wstring(value) : TwoDigits(value);
                c.FillRoundRect(x,cy-13,right,cy+13,7,p.white);
                c.DrawRoundRect(x,cy-13,right,cy+13,7,active ? p.selected : p.divider,active ? 1.5f : 1.f);
                if (active && digits_ == 0)
                    c.FillRoundRect(x+3,cy-10,right-3,cy+10,4,D2D1::ColorF(0xDCEBFF));
                c.Text(text.c_str(),c.centered.Get(),x,top,right,bottom,p.text);
                if (active && digits_ != 0) {
                    const float caret = (x + right + c.TextWidth(text,c.centered.Get())) * .5f;
                    c.FillRect(caret,cy-8,caret+1,cy+8,p.selected);
                }
                c.Text(IntervalUnits[part].For(language),c.body.Get(),right+5,top,x+layout.pitch,bottom,p.text);
            }
        } else if (row.kind == Kind::MultiChoice) {
            constexpr labels::Text all{L"全部",L"全部",L"All"},none{L"不记录",L"不記錄",L"None"};
            std::wstring selected;
            if (!row.value) selected=none.For(language);
            else if (row.value==(1<<row.options.size())-1) selected=all.For(language);
            else for (std::size_t j=0;j<row.options.size();++j) if (row.value & (1<<j)) {
                if (!selected.empty()) selected+=L"  ";
                selected+=row.options[j];
            }
            const float width=std::min(r-l-150.f,c.TextWidth(selected,c.detail.Get())+41.f);
            c.FillRoundRect(r-width-10,cy-13,r-10,cy+13,7,D2D1::ColorF(0xE8E8EC));
            c.Text(selected.c_str(),c.detail.Get(),r-width-5,top,r-36,bottom,p.text);
            c.Disclosure(r-9,cy);
        } else if (row.kind == Kind::NumericInput) {
            c.FillRoundRect(r-98,cy-13,r-10,cy+13,7,p.white);
            c.DrawRoundRect(r-98,cy-13,r-10,cy+13,7,p.divider);
            c.Text(std::to_wstring(row.value).c_str(),c.centered.Get(),r-98,top,r-10,bottom,p.text);
        } else if (row.kind == Kind::Switch) {
            c.Toggle(r, cy, row.value != 0, false, ToggleId(row.label));
        } else if (row.kind == Kind::Disclosure) {
            c.Disclosure(r, cy);
        } else if (row.kind == Kind::Editable) {
            c.EditableValue(row.detail.For(language), l, r, cy);
        } else if (row.kind == Kind::Choice) {
            c.Text(row.options.at(row.value).c_str(), c.detail.Get(), l + 147, top, r - 31, bottom, p.text);
            PopupBadge(c, r - 14, cy);
        } else if (row.kind == Kind::Color) {
            c.FillRoundRect(r - 51, cy - 10, r - 10, cy + 10, 5, D2D1::ColorF(static_cast<UINT32>(row.value)));
            c.DrawRoundRect(r - 51, cy - 10, r - 10, cy + 10, 5, D2D1::ColorF(0, .18f));
        } else if (row.kind == Kind::Slider) {
            const Track track(b, row.decimals >= 0 || row.readout);
            const int value = i == drag_ ? draft_ : row.value;
            const float position = track.left + (track.right - track.left) * (value - row.min) / (row.max - row.min);
            if (row.decimals >= 0) {
                c.Text(Decimal(value, row.decimals).c_str(), c.detail.Get(), track.right + 11, top, r - 10, bottom, p.secondary);
            } else if (row.readout) {
                c.Text(row.readout(value).c_str(), c.detail.Get(), track.right + 10, top, r - 5, bottom, p.secondary);
            } else {
                c.Text(row.low.For(language), c.note.Get(), track.left - 37, cy - 7, track.left - 4, cy + 10, secondary);
                c.Text(row.high.For(language), c.note.Get(), track.right + 10, cy - 7, r - 2, cy + 10, secondary);
            }
            c.FillRoundRect(track.left, cy - 2, track.right, cy + 2, 2, D2D1::ColorF(0xDFDFDF));
            if (position > track.left)
                c.FillRoundRect(track.left, cy - 2, position, cy + 2, 2, D2D1::ColorF(0x007AFF));
            const float radius = i == drag_ ? 10.5f : 9.f;
            c.FillEllipse(position, cy + .8f, radius + .6f, radius + .6f, D2D1::ColorF(0x000000u, 0.16f));
            c.FillEllipse(position, cy, radius, radius, p.white);
        }
        if (focus_ == i && hasFocus && !focusReset_ && intervalPart_ < 0)
            c.DrawRoundRect(l + 1, top + 1, r - 1, bottom - 1, 10, p.selected, 1.5f);
    }
}

int SettingsRows::RowAt(PageBounds b, float x, float y) const {
    if (x < b.left || x > b.right || y < Toolbar) return -1;
    y += b.scroll;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const auto& row = rows_[i];
        if (y < row.top || y >= row.top + row.height) continue;
        if (row.kind == Kind::Slider) {
            const Track track(b, row.decimals >= 0 || row.readout);
            if (x < track.left - 10 || x > track.right + 10) return -1;
        }
        return i;
    }
    return -1;
}

const SettingsRows::Section* SettingsRows::ResetBefore(int row) const {
    if (row < 0 || row >= static_cast<int>(rows_.size())) return nullptr;
    for (auto it = sections_.rbegin(); it != sections_.rend(); ++it) {
        if (it->first == static_cast<std::size_t>(row)) return it->reset ? &*it : nullptr;
    }
    return nullptr;
}

const SettingsRows::Section* SettingsRows::ResetAt(PageBounds b, float x, float y) const {
    if (Dragging() || y < Toolbar || y >= b.height || x < b.left) return nullptr;
    y += b.scroll;
    for (std::size_t i = 0; i < sections_.size(); ++i) {
        const auto& section = sections_[i];
        if (!section.reset || section.first >= rows_.size() ||
            (i + 1 < sections_.size() && sections_[i + 1].first == section.first)) continue;
        if (HitGroupReset(b.right, rows_[section.first].top - HeadingHeight, menuLanguage_, x, y))
            return &section;
    }
    return nullptr;
}

bool SettingsRows::Reset(const Section& section) {
    // Saving can rebuild the page synchronously and invalidate this section.
    const auto reset = section.reset;
    const auto generation = generation_;
    const bool saved = reset();
    if (generation == generation_) {
        error_ = saved ? labels::Empty : labels::SettingsSaveFailed;
        needsRefresh_ = true;
    }
    return true;
}

bool SettingsRows::Hit(PageBounds b, float x, float y) const {
    return ResetAt(b, x, y) || RowAt(b, x, y) >= 0;
}

bool SettingsRows::Apply(int index, int value) {
    if (index < 0 || index >= static_cast<int>(rows_.size())) return false;
    const auto generation = generation_;
    const auto commit = rows_[index].commit;
    const bool success = commit(value);
    if (generation != generation_) return true;
    error_ = success ? labels::Empty : labels::SettingsSaveFailed;
    if (success) rows_[index].value = value;
    return true;
}

bool SettingsRows::Activate(HWND hwnd, PageBounds b, int index, float clickX) {
    const auto& row = rows_[index];
    if (row.kind == Kind::Interval) {
        FocusInterval(index, IntervalLayout(b).Part(clickX));
        return true;
    }
    if (row.kind == Kind::Switch) return Apply(index, !row.value);
    if (row.kind == Kind::Action) return Apply(index, 0);
    if (row.kind == Kind::Disclosure || row.kind == Kind::Editable || row.kind == Kind::NumericInput) {
        // Opening a page can synchronously clear these rows.
        const auto open = row.open;
        if (!open) return false;
        open();
        return true;
    }
    if (row.kind == Kind::Color) {
        const auto generation = generation_;
        COLORREF custom[16]{};
        CHOOSECOLORW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = hwnd;
        dialog.lpCustColors = custom;
        dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
        dialog.rgbResult = RGB(row.value >> 16, row.value >> 8, row.value);
        if (!ChooseColorW(&dialog) || generation != generation_ || !IsWindow(hwnd)) return true;
        const auto rgb = dialog.rgbResult;
        return Apply(index, (GetRValue(rgb) << 16) | (GetGValue(rgb) << 8) | GetBValue(rgb));
    }
    if (row.kind != Kind::Choice && row.kind != Kind::Time && row.kind != Kind::MultiChoice) return false;
    const float scale = GetDpiForWindow(hwnd) / 96.f;
    POINT topLeft{std::lround((b.left + 147) * scale),
        std::lround((row.top - b.scroll) * scale)};
    POINT bottomRight{std::lround((b.right - 6) * scale),
        std::lround((row.top + row.height - b.scroll) * scale)};
    ClientToScreen(hwnd, &topLeft);
    ClientToScreen(hwnd, &bottomRight);
    const RECT anchor{topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
    // This call runs a nested message loop. A hotplug can rebuild the list.
    const auto generation = generation_;
    if (row.kind == Kind::MultiChoice) {
        TrackMultiChoiceMenu(hwnd,anchor,row.options,row.value,menuLanguage_,row.label.For(menuLanguage_),
            row.detail.For(menuLanguage_),[this,generation,index,hwnd](int mask) {
                if (generation != generation_ || !IsWindow(hwnd)) return false;
                Apply(index,mask);
                InvalidateRect(hwnd,nullptr,FALSE);
                return generation==generation_ && !*error_.simplified;
            });
        return true;
    }
    if (row.kind == Kind::Time) {
        const bool minutes = clickX >= b.right - 63.f;
        const int previous = row.value;
        std::vector<std::wstring> options;
        for (int i=0; i<(minutes ? 60 : 24); ++i) options.push_back(TwoDigits(i));
        auto field = anchor;
        if (!minutes) field.right -= std::lround(55*scale);
        field.left = field.right-std::lround(56*scale);
        const int selected = TrackChoiceMenu(hwnd,field,options,minutes ? previous%60 : previous/60,menuLanguage_);
        if (generation == generation_ && selected >= 0 && IsWindow(hwnd)) {
            const int value = minutes ? previous/60*60+selected : selected*60+previous%60;
            return Apply(index,value);
        }
        return true;
    }
    const int selection = TrackChoiceMenu(hwnd,anchor,row.options,row.value,menuLanguage_);
    if (generation == generation_ && selection >= 0 && IsWindow(hwnd))
        return Apply(index, selection);
    return true;
}

bool SettingsRows::Click(HWND hwnd, PageBounds b, float x, float y) {
    if (Dragging()) return false;
    if (intervalPart_ >= 0) {
        if (RowAt(b,x,y) == focus_) return Activate(hwnd,b,focus_,x);
        CommitInterval();
    }
    focus_ = -1;
    focusReset_ = false;
    if (const auto* section = ResetAt(b, x, y)) return Reset(*section);
    const int index = RowAt(b, x, y);
    if (index < 0) return false;
    if (rows_[index].kind != Kind::Slider) return Activate(hwnd, b, index, x);
    SetCapture(hwnd);
    if (GetCapture() != hwnd) return false;
    drag_ = index;
    draft_ = rows_[index].value;
    return Drag(hwnd, b, x, false);
}

bool SettingsRows::Drag(HWND hwnd, PageBounds b, float x, bool finish) {
    if (drag_ < 0) return false;
    const auto& row = rows_[drag_];
    const Track track(b, row.decimals >= 0 || row.readout);
    const auto previous = draft_;
    draft_ = row.min + row.step * static_cast<int>(std::lround(track.Fraction(x) * (row.max - row.min) / row.step));
    if (finish) {
        const int index = drag_;
        drag_ = -1;
        if (GetCapture() == hwnd) ReleaseCapture();
        return Apply(index, draft_);
    }
    if (previous != draft_ && row.preview) row.preview(draft_);
    return true;
}

void SettingsRows::Cancel(HWND hwnd) {
    intervalPart_ = -1;
    focus_ = -1;
    focusReset_ = false;
    if (drag_ < 0) return;
    drag_ = -1;
    if (GetCapture() == hwnd) ReleaseCapture();
}

bool SettingsRows::Key(HWND hwnd, PageBounds b, WPARAM key, float& scroll) {
    if (rows_.empty() || Dragging()) return false;
    if (intervalPart_ >= 0 && IntervalKey(key)) return true;
    const int count = static_cast<int>(rows_.size());
    if (focus_ >= count || (focusReset_ && !ResetBefore(focus_))) {
        focus_ = -1;
        focusReset_ = false;
    }
    if (key == VK_TAB || key == VK_UP || key == VK_DOWN) {
        const bool reverse = key == VK_UP || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
        if (focusReset_ && !reverse) {
            focusReset_ = false;
        } else if (key == VK_TAB && reverse && !focusReset_ && ResetBefore(focus_)) {
            focusReset_ = true;
        } else {
            focus_ = reverse ? (focus_ <= 0 ? count - 1 : focus_ - 1) : (focus_ + 1) % count;
            focusReset_ = key == VK_TAB && !reverse && ResetBefore(focus_);
        }
        const auto& row = rows_[focus_];
        if (row.kind == Kind::Interval && !focusReset_ && key == VK_TAB)
            FocusInterval(focus_, reverse ? 2 : 0);
        const bool first = std::any_of(sections_.begin(), sections_.end(),
            [this](const Section& s) { return s.first == static_cast<std::size_t>(focus_); });
        const float upper = row.top - Toolbar - 6 - (first ? HeadingHeight : 0.f);
        scroll = std::clamp(scroll, std::clamp(row.top + row.height + 8 - b.height, 0.f, upper), upper);
        return true;
    }
    if (focus_ < 0 || focus_ >= count) return false;
    if (focusReset_)
        return (key == VK_SPACE || key == VK_RETURN) && Reset(*ResetBefore(focus_));
    const auto& row = rows_[focus_];
    if (row.kind == Kind::Time && (key==VK_LEFT || key==VK_RIGHT))
        return Activate(hwnd,b,focus_,key==VK_RIGHT ? b.right-36 : b.right-91);
    if (row.kind == Kind::Interval && (key==VK_LEFT || key==VK_RIGHT)) {
        FocusInterval(focus_,key==VK_RIGHT ? 2 : 0);
        return true;
    }
    if (row.kind == Kind::Slider) {
        if (key == VK_HOME || key == VK_END) return Apply(focus_, key == VK_HOME ? row.min : row.max);
        if (key != VK_LEFT && key != VK_RIGHT) return false;
        return Apply(focus_, std::clamp(row.value + (key == VK_LEFT ? -row.step : row.step), row.min, row.max));
    }
    return (key == VK_SPACE || key == VK_RETURN) && Activate(hwnd, b, focus_);
}
}
