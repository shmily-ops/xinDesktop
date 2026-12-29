#include "apps/settings-shell/todos/todo_page.h"
#include "apps/settings-shell/ui/choice_menu.h"
#include "apps/settings-shell/widgets/desktop_widget_controller.h"
#include "core/todo/todo_time.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace lume::remake {
namespace {
using labels::Text;
using calendar::Date;
using namespace D2D1;
constexpr Text ListLabel{L"列表", L"列表", L"List"};
constexpr Text MatrixLabel{L"四象限", L"四象限", L"Quadrants"};
constexpr Text NewTask{L"新建任务", L"新增任務", L"New task"};
constexpr Text Today{L"今天", L"今天", L"Today"};
constexpr Text Periods[]{{L"日", L"日", L"Day"}, {L"周", L"週", L"Week"}, {L"月", L"月", L"Month"}};
constexpr Text AllDay{L"全天", L"全天", L"All day"};
constexpr Text NoTasks{L"没有任务", L"沒有任務", L"No tasks"};
constexpr Text Pending{L"待办", L"待辦", L"To do"};
constexpr Text Completed{L"已完成", L"已完成", L"Completed"};
constexpr Text Unavailable{L"无法写入待办清单", L"無法寫入待辦清單", L"Can’t save tasks"};
constexpr Text OpenFailed{L"无法打开任务", L"無法開啟任務", L"Can’t open this task"};
constexpr Text Quadrants[]{
    {L"重要且紧急", L"重要且緊急", L"Important & urgent"},
    {L"重要不紧急", L"重要不緊急", L"Important, not urgent"},
    {L"不重要但紧急", L"不重要但緊急", L"Urgent, not important"},
    {L"不重要不紧急", L"不重要不緊急", L"Neither important nor urgent"}};
constexpr unsigned Colors[]{0xEF5B66, 0xDC9300, 0x437AF1, 0x15AA89};
constexpr float ContentTop = 107.f, GridTop = 180.f, Gap = 12.f;
constexpr float Gutter = 50.f, Hour = 54.f, Minute = Hour / 60.f;
constexpr int HeaderItems = 4;

bool Contains(D2D1_RECT_F r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
std::wstring TwoDigits(int n) {
    return (n < 10 ? L"0" : L"") + std::to_wstring(n);
}
std::wstring MonthName(Date d, bool english) {
    constexpr const wchar_t* months[]{L"January", L"February", L"March", L"April", L"May", L"June",
        L"July", L"August", L"September", L"October", L"November", L"December"};
    if (english) return months[d.month - 1] + std::wstring(L" ") + std::to_wstring(d.year);
    return std::to_wstring(d.year) + L"年" + std::to_wstring(d.month) + L"月";
}
std::wstring DayName(Date d, Date today, std::string_view language) {
    if (d == today) return Today.For(language);
    const auto prefix = d.year == today.year ? L"" : std::to_wstring(d.year) + L"/";
    return prefix + std::to_wstring(d.month) + L"/" + std::to_wstring(d.day);
}
void Plus(SettingsCanvas& c, float x, float y, D2D1_COLOR_F color) {
    c.FillRoundRect(x - 5.5f, y - .8f, x + 5.5f, y + .8f, .8f, color);
    c.FillRoundRect(x - .8f, y - 5.5f, x + .8f, y + 5.5f, .8f, color);
}
RECT ScreenBounds(HWND window, D2D1_RECT_F r) {
    const float scale = GetDpiForWindow(window) / 96.f;
    RECT anchor{std::lround(r.left*scale), std::lround(r.top*scale),
        std::lround(r.right*scale), std::lround(r.bottom*scale)};
    MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
    return anchor;
}
}

struct TodoPage::Data {
    platform::windows::CalendarTodoPort port;
    platform::windows::CalendarTodoView tasks;
    struct Group {
        std::vector<size_t> rows;
        D2D1_RECT_F rect{};
    };
    struct Cell : Group {
        size_t overflow = 0;
        std::vector<platform::windows::CalendarTimeBlock> blocks;
    };
    std::array<Group, 4> groups;
    std::array<calendar::DayCell, 42> days{};
    std::array<Cell, 42> cells;
    size_t count = 0;
    std::vector<Item> items;
    int fixedCount = HeaderItems;
    float fixedBottom = ContentTop;
    PageBounds bounds{};
    float bottom = 0;
};

TodoPage::TodoPage(DesktopWidgetController& controller, float& scroll, Capture capture)
    : controller_(controller), scroll_(scroll), capture_(std::move(capture)) {}
TodoPage::~TodoPage() = default;

void TodoPage::SetAnimationsEnabled(bool enabled) {
    animated_ = enabled;
    if (!enabled) SnapAnimations();
}
void TodoPage::SnapAnimations() {
    slide_.Snap(1);
    outgoing_.Reset();
    hovered_ = -1;
    hover_.Snap(0);
}
bool TodoPage::HasAnimations(MotionValue::TimePoint now) const {
    return animated_ && (slide_.Active(now) || hover_.Active(now));
}
void TodoPage::Transition(float direction, float top) {
    if (!animated_ || !window_) return;
    outgoing_ = capture_(top);
    direction_ = direction;
    transitionTop_ = top;
    slide_.Snap(0);
    slide_.Retarget(1, MotionValue::Clock::now(), MotionValue::Duration(direction ? 225 : 175));
}
bool TodoPage::Hover(PageBounds b, float x, float y) {
    const auto index = At(b, x, y);
    if (index == hovered_) return false;
    hovered_ = index;
    hover_.Snap(0);
    if (index >= 0) hover_.Retarget(1, MotionValue::Clock::now(), MotionValue::Duration(animated_ ? 115 : 0));
    return true;
}

void TodoPage::Hide() {
    SnapAnimations();
    if (window_) KillTimer(window_, DayTimer);
    window_ = nullptr;
    data_.reset();
    focus_ = -1;
}

void TodoPage::RefreshClock() {
    if (data_ && data_->port.refreshTime) data_->port.refreshTime();
    Build();
}

void TodoPage::Build() {
    if (!window_) return;
    KillTimer(window_, DayTimer);
    auto previous = std::move(data_);
    data_ = std::make_unique<Data>();
    auto& port = data_->port;
    port = controller_.TodoPort();
    error_ = Unavailable;
    if (!port.read || !port.dispatch || !port.now || !port.time) { data_.reset(); return; }
    const auto now = port.now();
    const auto local = port.time->ToLocal(now);
    if (!local) { data_.reset(); return; }
    if (selected_ == today_) selected_ = local->date;
    today_ = local->date;
    // One wakeup at the local date boundary. Use the first valid hour if
    // the time zone skips midnight, and don't keep a timer when hidden.
    if (const auto next = calendar::AddDays(today_, 1)) {
        for (int h = 0; h < 24; ++h) {
            const auto start = todo::ResolveLocal({*next, h}, *port.time);
            if (!start || *start <= now) continue;
            SetTimer(window_, DayTimer, static_cast<UINT>(*start - now + 100), nullptr);
            break;
        }
    }
    auto snapshot = port.read();
    if (previous) {
        const auto& prior = previous->tasks.Snapshot().tasks;
        const bool changed = snapshot.tasks.size() > prior.size() ||
            (snapshot.tasks.size() < prior.size() && !prior[snapshot.tasks.size()].projected) ||
            !std::equal(snapshot.tasks.begin(), snapshot.tasks.end(), prior.begin(),
                [](const auto& a, const auto& b) {
                    return a.id == b.id && a.updatedAt == b.updatedAt && a.completed == b.completed;
                });
        if (changed) Transition(0, ContentTop);
    }
    data_->tasks.Update(std::move(snapshot), port.time);
    if (data_->tasks.Snapshot().writable) error_ = labels::Empty;
    Group();
}

void TodoPage::Group() {
    auto& d = *data_;
    hovered_ = -1;
    hover_.Snap(0);
    d.items.clear();
    for (auto& group : d.groups) group = {};
    for (auto& cell : d.cells) cell = {};
    d.count = 0;
    std::vector<Date> dates;
    if (view_ == View::Calendar) {
        const auto y = selected_.year, m = selected_.month;
        if (period_ == Period::Month) {
            d.days = calendar::MonthGrid(y, m, today_, 0);
            d.count = 7 * ((calendar::Weekday({y, m, 1}) + calendar::DaysInMonth(y, m) + 6) / 7);
        } else {
            d.count = period_ == Period::Week ? 7 : 1;
            const auto offset = period_ == Period::Week ? calendar::Weekday(selected_) : 0;
            for (size_t i = 0; i < d.count; ++i) {
                const auto date = calendar::AddDays(selected_, static_cast<int>(i) - offset);
                d.days[i] = {date.value_or(Date{}), true, date == today_, date.has_value()};
            }
        }
        for (size_t i = 0; i < d.count; ++i)
            if (d.days[i].selectable) dates.push_back(d.days[i].date);
    }
    d.tasks.PrepareDays(std::move(dates));
    const auto& tasks = d.tasks.Snapshot().tasks;
    std::vector<size_t> order;
    for (size_t i = 0; i < tasks.size(); ++i)
        if (!tasks[i].deletedAt && (view_ == View::Calendar || !tasks[i].projected)) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const auto& left = tasks[a];
        const auto& right = tasks[b];
        if (left.completed != right.completed) return !left.completed;
        const auto start = [](const auto& t) {
            return t.schedule ? t.schedule->startAt : t.dueAt.value_or(std::numeric_limits<todo::Millis>::max());
        };
        return start(left) < start(right);
    });
    for (const size_t i : order) {
        const auto& task = tasks[i];
        if (view_ == View::List) d.groups[task.completed ? 1 : 0].rows.push_back(i);
        else if (view_ == View::Matrix) d.groups[task.quadrant - 1].rows.push_back(i);
        else if (task.day) {
            auto last = *task.day;
            if (task.schedule) {
                // Intervals are half-open: a task ending at midnight belongs to the previous day.
                if (auto end = d.port.time->ToLocal(task.schedule->endAt - 1)) last = end->date;
            }
            if (*task.day <= selected_ && selected_ <= last) d.groups[0].rows.push_back(i);
            const auto start = task.schedule ? d.port.time->ToLocal(task.schedule->startAt) : std::nullopt;
            const auto end = task.schedule ? d.port.time->ToLocal(task.schedule->endAt) : std::nullopt;
            const auto minutes = [](const auto& t) { return t.hour * 60.f + t.minute; };
            const bool timed = start && end && (minutes(*start) || minutes(*end) || start->date == end->date);
            for (size_t j = 0; j < d.count; ++j) {
                const auto date = d.days[j].date;
                if (!d.days[j].selectable || date < *task.day || date > last) continue;
                if (period_ == Period::Month || !timed) d.cells[j].rows.push_back(i);
                else {
                    const float from = date == start->date ? minutes(*start) : 0.f;
                    const float to = date == end->date ? minutes(*end) : 1440.f;
                    // Short blocks need a readable title even in the final minutes of the day.
                    const float top = std::min(from, 1440.f - 21.f / Minute);
                    d.cells[j].blocks.push_back({i, top, std::max(to, top + 21.f / Minute), 0, 1, start, end});
                }
            }
        }
    }
    for (size_t j = 0; j < d.count; ++j) platform::windows::ArrangeTimeBlocks(d.cells[j].blocks);
}

// Share one geometry pass across rendering, hit-testing and keyboard traversal.
// The four toolbar controls stay fixed; the remaining items use document coordinates.
void TodoPage::Layout(PageBounds b) const {
    auto& d = *data_;
    if (!d.items.empty() && d.bounds.left == b.left && d.bounds.right == b.right && d.bounds.height == b.height) return;
    d.bounds = b;
    d.fixedCount = HeaderItems;
    d.fixedBottom = ContentTop;
    d.items.clear();
    const float segment = language_ == "en" ? 89.f : 76.f;
    for (size_t i = 0; i < 3; ++i) {
        const float x = b.left + static_cast<float>(i) * segment;
        d.items.push_back({RectF(x, 64, x + segment, 94), Action::Tab, i});
    }
    d.items.push_back({RectF(b.right - (language_ == "en" ? 102.f : 96.f), 64, b.right, 94), Action::Add});
    const auto card = [&](size_t i, D2D1_RECT_F r, float header, float line) {
        auto& group = d.groups[i];
        group.rect = r;
        if (view_ == View::List) {
            d.items.push_back({RectF(r.left, r.top, r.right, r.top + header), Action::Fold, i});
            if (collapsed_[i]) return;
        }
        if (view_ == View::Matrix)
            d.items.push_back({RectF(r.right - 40, r.top + 6, r.right - 8, r.top + 38), Action::Add, i + 1});
        float y = r.top + header;
        for (const auto row : group.rows) {
            d.items.push_back({RectF(r.left + 6, y, r.right - 6, y + line), Action::Task, row});
            y += line;
        }
    };
    float top = ContentTop;
    if (view_ == View::Matrix) {
        const float middle = (b.left + b.right) / 2;
        const float halfHeight = std::max(140.f, (b.height - top - Gap - 18.f) / 2);
        for (size_t i : {0u, 2u}) {
            const auto n = std::max(d.groups[i].rows.size(), d.groups[i+1].rows.size());
            const float h = std::max(halfHeight, 54.f + static_cast<float>(n) * 38);
            card(i, RectF(b.left, top, middle - Gap / 2, top + h), 44, 38);
            card(i+1, RectF(middle + Gap / 2, top, b.right, top + h), 44, 38);
            top += h + Gap;
        }
    } else if (view_ == View::List) {
        for (size_t i : {0u, 1u}) {
            const auto n = d.groups[i].rows.size();
            if (!n && (i == 1 || !d.groups[1].rows.empty())) continue;
            const float h = collapsed_[i] ? 40.f : n ? 48.f + static_cast<float>(n) * 44 :
                std::max(160.f, b.height - top - 18);
            card(i, RectF(b.left, top, b.right, top + h), 40, 44);
            top += h + Gap;
        }
    } else {
        LayoutCalendar(b);
        top = (period_ == Period::Month ? d.cells[d.count-1].rect.bottom : d.fixedBottom + 24*Hour) + Gap;
        const float hday = std::max(96.f, 48.f + static_cast<float>(d.groups[0].rows.size()) * 44);
        card(0, RectF(b.left, top, b.right, top+hday), 40, 44);
        top += hday + Gap;
    }
    d.bottom = top - Gap;
}

void TodoPage::LayoutCalendar(PageBounds b) const {
    auto& d = *data_;
    const float right = b.right - 10;
    d.items.push_back({RectF(right-210, 116, right-137, 144), Action::PeriodMenu});
    d.items.push_back({RectF(right-125, 116, right-92, 144), Action::Previous});
    d.items.push_back({RectF(right-92, 116, right-33, 144), Action::Today});
    d.items.push_back({RectF(right-33, 116, right, 144), Action::Next});
    if (period_ != Period::Month) return LayoutTimeline(b);
    d.fixedCount = static_cast<int>(d.items.size());
    d.fixedBottom = GridTop;
    const float w = (b.right - b.left) / 7;
    const float h = std::max(72.f, (b.height - GridTop - 18) / static_cast<float>(d.count / 7));
    const size_t slots = static_cast<size_t>((h - 28) / 21);
    for (size_t i = 0; i < d.count; ++i) {
        auto& cell = d.cells[i];
        const float x = b.left + w * static_cast<float>(i % 7);
        const float y = GridTop + h * static_cast<float>(i / 7);
        cell.rect = RectF(x, y, x+w, y+h);
        if (!d.days[i].selectable) continue;
        d.items.push_back({cell.rect, Action::Date, i});
        const bool more = cell.rows.size() > slots;
        const auto shown = more ? slots - 1 : cell.rows.size();
        cell.overflow = cell.rows.size() - shown;
        float line = y + 27;
        for (size_t j = 0; j < shown; ++j) {
            d.items.push_back({RectF(x+3, line, x+w-3, line+19), Action::Chip, cell.rows[j]});
            line += 21;
        }
        if (more) d.items.push_back({RectF(x+3, line, x+w-3, line+19), Action::More, i});
    }
}

void TodoPage::LayoutTimeline(PageBounds b) const {
    auto& d = *data_;
    const float width = (b.right - b.left - Gutter) / static_cast<float>(d.count);
    size_t lines = 1;
    for (size_t col = 0; col < d.count; ++col) {
        auto& cell = d.cells[col];
        lines = std::max(lines, std::min<size_t>(2, cell.rows.size()));
    }
    d.fixedBottom = GridTop + 28 + static_cast<float>(lines) * 21;
    for (size_t col = 0; col < d.count; ++col) {
        auto& cell = d.cells[col];
        const float x = b.left + Gutter + width * static_cast<float>(col);
        cell.rect = RectF(x, GridTop, x+width, d.fixedBottom);
        if (!d.days[col].selectable) continue;
        d.items.push_back({cell.rect, Action::Date, col});
        const size_t shown = std::min(cell.rows.size(), lines);
        cell.overflow = cell.rows.size() - shown;
        for (size_t j = 0; j < shown; ++j) {
            const float y = GridTop + 26 + 21 * static_cast<float>(j);
            d.items.push_back({RectF(x+2, y, x+width-2, y+19), Action::Chip, cell.rows[j]});
        }
        if (cell.overflow)
            d.items.push_back({RectF(x+width-std::min(width-22, 34.f), GridTop+3, x+width-1, GridTop+23), Action::More, col});
    }
    d.fixedCount = static_cast<int>(d.items.size());
    for (size_t col = 0; col < d.count; ++col) {
        const auto& cell = d.cells[col];
        for (const auto& block : cell.blocks) {
            const auto laneWidth = width / static_cast<float>(block.lanes);
            const float x = cell.rect.left + static_cast<float>(block.lane) * laneWidth;
            const float gap = std::min(2.f, laneWidth * .08f);
            d.items.push_back({RectF(x+gap, d.fixedBottom+block.start*Minute+1,
                x+laneWidth-gap, d.fixedBottom+block.end*Minute-1), Action::Timed, block.task, d.days[col].date});
        }
    }
}

float TodoPage::Bottom(PageBounds b) const {
    if (!data_) return 0;
    Layout(b);
    return data_->bottom;
}

int TodoPage::At(PageBounds b, float x, float y) const {
    if (!data_) return -1;
    Layout(b);
    const auto& items = data_->items;
    const int end = y < data_->fixedBottom ? data_->fixedCount : static_cast<int>(items.size());
    const int first = y < data_->fixedBottom ? 0 : data_->fixedCount;
    for (int i = end - 1; i >= first; --i)
        if (Contains(items[i].rect, x, first ? y + b.scroll : y)) return i;
    return -1;
}

bool TodoPage::Hit(PageBounds b, float x, float y) const {
    if (At(b, x, y) >= 0) return true;
    return data_ && view_ == View::Calendar && period_ != Period::Month &&
        x >= b.left + Gutter && x < b.right && y >= data_->fixedBottom && y + b.scroll < data_->fixedBottom + 24*Hour;
}

bool TodoPage::AddAt(PageBounds b, float x, float y) {
    if (!Hit(b, x, y)) return false;
    if (!data_->tasks.Snapshot().writable) return true;
    const int start = 30 * static_cast<int>((y + b.scroll - data_->fixedBottom) / (Hour / 2));
    for (size_t col = 0; col < data_->count; ++col) {
        const auto& cell = data_->cells[col];
        if (x < cell.rect.left || x >= cell.rect.right || !data_->days[col].selectable) continue;
        selected_ = data_->days[col].date;
        Group();
        error_ = controller_.OpenTask(selected_, {}, todo::DefaultQuadrant, start,
            ScreenBounds(window_, RectF(x-4, y-4, x+4, y+4))) ? labels::Empty : OpenFailed;
        return true;
    }
    return false;
}

void TodoPage::Select(Date date) {
    if (!calendar::IsValidDate(date)) return;
    if (date != selected_) Transition(date > selected_ ? 1.f : -1.f, 151);
    selected_ = date;
    if (period_ == Period::Month) scroll_ = 0;
    Group();
}

void TodoPage::ChangePeriod(D2D1_RECT_F r) {
    const auto anchor = ScreenBounds(window_, r);
    const std::vector<std::wstring> names{Periods[0].For(language_), Periods[1].For(language_), Periods[2].For(language_)};
    const int current = static_cast<int>(period_);
    const int choice = TrackChoiceMenu(window_, anchor, names, current, language_);
    if (!data_ || choice < 0 || choice > 2 || choice == current) return;
    Transition(choice > current ? 1.f : -1.f, ContentTop);
    period_ = static_cast<Period>(choice);
    scroll_ = 0;
    Group();
}

RECT TodoPage::Trigger(const Item& item, bool fixed) const {
    auto r = item.rect;
    if (!fixed) {
        r.top = std::max(data_->fixedBottom, r.top-scroll_);
        r.bottom = std::min(data_->bounds.height, r.bottom-scroll_);
    }
    r.right = std::min(r.right, r.left+150.f);
    r.bottom = std::min(r.bottom, r.top+44.f);
    return ScreenBounds(window_, r);
}

void TodoPage::Activate(Item item, bool check, std::optional<RECT> trigger) {
    auto& d = *data_;
    const auto& snapshot = d.tasks.Snapshot();
    error_ = snapshot.writable ? labels::Empty : Unavailable;
    switch (item.action) {
    case Action::Fold:
        Transition(0, std::max(ContentTop, item.rect.top - scroll_));
        collapsed_[item.index] = !collapsed_[item.index];
        d.items.clear();
        hovered_ = -1;
        return;
    case Action::PeriodMenu: ChangePeriod(item.rect); return;
    case Action::Tab:
        if (view_ == static_cast<View>(item.index)) return;
        Transition(item.index > static_cast<size_t>(view_) ? 1.f : -1.f, ContentTop);
        view_ = static_cast<View>(item.index);
        scroll_ = 0;
        Group();
        return;
    case Action::Previous:
    case Action::Next: {
        if (period_ != Period::Month) {
            const int days = period_ == Period::Day ? 1 : 7;
            if (auto date = calendar::AddDays(selected_, item.action == Action::Previous ? -days : days)) Select(*date);
            return;
        }
        const Date first{selected_.year, selected_.month, 1};
        const int step = item.action == Action::Previous ? -1 : calendar::DaysInMonth(first.year, first.month);
        if (auto date = calendar::AddDays(first, step)) {
            date->day = std::min(selected_.day, calendar::DaysInMonth(date->year, date->month));
            Select(*date);
        }
        return;
    }
    case Action::Today: Select(today_); scroll_ = 0; return;
    case Action::More:
    case Action::Date: {
        const auto date = d.days[item.index].date;
        const bool details = item.action == Action::More || (date == selected_ && period_ == Period::Month);
        Select(date);
        Layout(d.bounds);
        if (details) scroll_ = d.groups[0].rect.top - d.fixedBottom;
        else if (period_ == Period::Month) {
            // Keep the selected cell in view on short displays.
            for (size_t j = 0; j < d.count; ++j)
                if (d.days[j].date == date) scroll_ = std::max(0.f, d.cells[j].rect.bottom - d.bounds.height);
        }
        return;
    }
    case Action::Add:
        if (snapshot.writable && !controller_.OpenTask(view_ == View::Calendar ? selected_ : today_, {},
                item.index ? static_cast<int>(item.index) : todo::DefaultQuadrant, {}, trigger)) error_ = OpenFailed;
        return;
    case Action::Chip:
    case Action::Timed:
    case Action::Task: {
        if (!snapshot.writable) return;
        const auto& task = snapshot.tasks[item.index];
        if (!check || task.projected) {
            if (!controller_.OpenTask(task.day.value_or(today_), task.id, task.quadrant, {}, trigger)) error_ = OpenFailed;
            return;
        }
        todo::Command command;
        command.scope = snapshot.scope;
        command.type = task.completed ? todo::CommandType::Restore : todo::CommandType::Complete;
        command.id = task.id;
        if (!d.port.dispatch(command).ok) error_ = Unavailable;
        // The shared session posts the same change notification for all editors.
        return;
    }
    }
}

bool TodoPage::Click(HWND, PageBounds b, float x, float y) {
    const int i = At(b, x, y);
    focus_ = -1;
    if (i < 0) return AddAt(b, x, y);
    const auto item = data_->items[i];
    const auto trigger = item.action == Action::Add ? Trigger(item, i < data_->fixedCount) :
        ScreenBounds(window_, RectF(x-6, y-6, x+6, y+6));
    Activate(item, item.rect.right - item.rect.left >= 36 &&
        x < item.rect.left + (item.action == Action::Task ? 34.f : 18.f), trigger);
    return true;
}

bool TodoPage::Key(HWND, PageBounds b, WPARAM key, float& scroll) {
    if (!data_) return false;
    Layout(b);
    const auto& items = data_->items;
    const int count = static_cast<int>(items.size());
    if (focus_ >= count || key == VK_ESCAPE) focus_ = -1;
    if (key == VK_ESCAPE) return true;
    if (key == VK_RETURN || key == VK_SPACE) {
        if (focus_ < 0) return false;
        Activate(items[focus_], key == VK_SPACE, Trigger(items[focus_], focus_ < data_->fixedCount));
        return true;
    }
    if (key == 'N' && GetKeyState(VK_CONTROL) < 0) {
        Activate(items[3], false, Trigger(items[3], true));
        return true;
    }
    const bool reverse = key == VK_UP || key == VK_LEFT || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
    if (key != VK_DOWN && key != VK_UP && key != VK_TAB && key != VK_LEFT && key != VK_RIGHT) return false;
    if (focus_ >= 0 && items[focus_].action == Action::Tab && (key == VK_LEFT || key == VK_RIGHT)) {
        focus_ = (focus_ + (reverse ? 2 : 1)) % 3;
        Activate(items[focus_], false);
        return true;
    }
    if (focus_ >= 0 && items[focus_].action == Action::Date && key != VK_TAB) {
        const int step = (key == VK_UP || key == VK_DOWN) ? 7 : 1;
        const auto date = calendar::AddDays(data_->days[items[focus_].index].date, reverse ? -step : step);
        if (!date) return true;
        Select(*date);
        Layout(b);
        for (int i = 0; i < static_cast<int>(items.size()); ++i)
            if (items[i].action == Action::Date && data_->days[items[i].index].date == *date) { focus_ = i; break; }
    } else if (focus_ < 0) focus_ = reverse ? count - 1 : static_cast<int>(view_);
    else focus_ = (focus_ + (reverse ? count - 1 : 1)) % count;
    if (focus_ >= data_->fixedCount) {
        const auto r = items[focus_].rect;
        scroll = std::max(0.f, std::min(r.top - data_->fixedBottom, std::max(scroll, r.bottom - b.height + 6)));
    }
    return true;
}

void TodoPage::PaintGroups(SettingsCanvas& c, PageBounds b) const {
    const Palette p;
    const bool matrix = view_ == View::Matrix;
    for (size_t i = 0; i < data_->groups.size(); ++i) {
        const auto& group = data_->groups[i];
        const auto r = group.rect;
        if (r.bottom <= b.scroll + ContentTop || r.top >= b.scroll + b.height) continue;
        const bool list = view_ == View::List;
        if (list) {
            const float x = r.left+8, y = r.top+20;
            c.SetBrush(p.tertiary);
            const auto mid = collapsed_[i] ? Point2F(x+2, y) : Point2F(x, y+2);
            c.target->DrawLine(collapsed_[i] ? Point2F(x-2, y-4) : Point2F(x-4, y-2), mid, c.brush.Get(), 1.6f);
            c.target->DrawLine(mid, collapsed_[i] ? Point2F(x-2, y+4) : Point2F(x+4, y-2), c.brush.Get(), 1.6f);
            const float width = language_ == "en" ? (i ? 88.f : 46.f) : (i ? 49.f : 34.f);
            c.Text((i ? Completed : Pending).For(language_), c.title.Get(), r.left+20, r.top, r.left+20+width,
                r.top+40, p.text);
            c.Text(std::to_wstring(group.rows.size()).c_str(), c.body.Get(), r.left+24+width, r.top,
                r.right, r.top+40, p.tertiary);
            if (collapsed_[i]) continue;
        }
        c.FillRoundRect(r.left, r.top+(list ? 40.f : 0.f), r.right, r.bottom, 12, p.card);
        if (matrix) {
            const ColorF color(Colors[i]);
            constexpr const wchar_t* numbers[]{L"I", L"II", L"III", L"IV"};
            c.FillEllipse(r.left+23, r.top+22, 9, 9, color);
            c.Text(numbers[i], c.wallpaperLabel.Get(), r.left+14, r.top+12, r.left+32, r.top+32, p.white);
            const float left = r.left + 39, right = r.right - 37;
            const bool compact = language_ == "en" && right - left < 196;
            if (compact) {
                const auto alignment = c.note->GetParagraphAlignment();
                c.note->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                c.Text(Quadrants[i].For(language_), c.note.Get(), left, r.top, right, r.top+44, color);
                c.note->SetParagraphAlignment(alignment);
            } else c.Text(Quadrants[i].For(language_), c.semibold.Get(), left, r.top, right, r.top+44, color);
            Plus(c, r.right-24, r.top+22, p.secondary);
        } else if (!list) {
            const auto heading = DayName(selected_, today_, language_);
            c.Text(heading.c_str(), c.semibold.Get(), r.left+16, r.top, r.right-60, r.top+40, p.text);
            c.Text(std::to_wstring(group.rows.size()).c_str(), c.detail.Get(),
                r.right-60, r.top, r.right-16, r.top+40, p.secondary);
        }
        if (group.rows.empty())
            c.Text(NoTasks.For(language_), c.centered.Get(), r.left, r.top+26, r.right, r.bottom, p.tertiary);
    }
}

void TodoPage::PaintCalendarHeader(SettingsCanvas& c, PageBounds b) const {
    const auto& d = *data_;
    const Palette p;
    const bool en = language_ == "en";
    const float right = b.right - 10;
    auto name = MonthName(selected_, en);
    if (period_ == Period::Day) {
        if (en) name.insert(name.find(L' '), L" " + std::to_wstring(selected_.day) + L",");
        else name += std::to_wstring(selected_.day) + L"日";
    }
    c.Text(name.c_str(), c.title.Get(), b.left+6, ContentTop, right-218, 153, p.text);
    c.DrawRoundRect(right-210, 116, right-137, 144, 7, p.divider);
    c.Text(Periods[static_cast<size_t>(period_)].For(language_), c.centered.Get(), right-208, 116, right-154, 144, p.text);
    c.SetBrush(p.secondary);
    c.target->DrawLine(Point2F(right-155, 128), Point2F(right-151, 132), c.brush.Get(), 1.4f);
    c.target->DrawLine(Point2F(right-151, 132), Point2F(right-147, 128), c.brush.Get(), 1.4f);
    c.DrawRoundRect(right-125, 116, right, 144, 7, p.divider);
    for (const float x : {right-92, right-33}) c.FillRect(x-.5f, 116, x+.5f, 144, p.divider);
    c.DrawChevron(right-108, 130, true, true, p);
    c.Text(Today.For(language_), c.centered.Get(), right-92, 116, right-33, 144, p.text);
    c.DrawChevron(right-16, 130, false, true, p);
    constexpr const wchar_t* cn[]{L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六"};
    constexpr const wchar_t* tw[]{L"週日", L"週一", L"週二", L"週三", L"週四", L"週五", L"週六"};
    constexpr const wchar_t* us[]{L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
    for (size_t col = 0; col < (period_ == Period::Day ? 1u : 7u); ++col) {
        const auto r = d.cells[col].rect;
        const auto i = period_ == Period::Day ? static_cast<size_t>(calendar::Weekday(selected_)) : col;
        c.Text(en ? us[i] : language_ == "zh-TW" ? tw[i] : cn[i],
            c.wallpaperLabel.Get(), r.left, 151, r.right, GridTop, p.secondary);
    }
    if (period_ == Period::Month) c.FillRect(b.left, GridTop-1, b.right, GridTop, ColorF(0xE7E7EA));
    else {
        c.Text(AllDay.For(language_), c.wallpaperLabel.Get(), b.left, GridTop+21, b.left+Gutter-4, d.fixedBottom, p.secondary);
        PaintDates(c, b);
    }
}

void TodoPage::PaintDates(SettingsCanvas& c, PageBounds b) const {
    const auto& d = *data_;
    const Palette p;
    const bool month = period_ == Period::Month;
    const auto border = ColorF(0xE7E7EA);
    for (size_t i = 0; i < d.count; ++i) {
        const auto& day = d.days[i];
        const auto r = d.cells[i].rect;
        if (month && (r.bottom <= b.scroll + GridTop || r.top >= b.scroll + b.height)) continue;
        const bool selected = day.selectable && day.date == selected_;
        if (selected || !day.currentMonth)
            c.FillRect(r.left, r.top, r.right, r.bottom, selected ? ColorF(0xF0F5FF) : ColorF(0xFAFAFB));
        if (day.today) c.FillEllipse(r.left+15, r.top+13.5f, 10.5f, 10.5f, p.selected);
        if (day.selectable)
            c.Text(std::to_wstring(day.date.day).c_str(), c.centered.Get(), r.left, r.top, r.left+30, r.top+27,
                day.today ? p.white : selected ? p.selected : day.currentMonth ? p.text : p.tertiary);
        if (selected && !day.today) c.DrawRoundRect(r.left+1, r.top+1, r.right-1, r.bottom-1, 4, p.selected);
        c.FillRect(r.left-.5f, r.top, r.left+.5f, r.bottom, border);
        c.FillRect(r.left, r.top-.5f, r.right, r.top+.5f, border);
    }
    const float bottom = d.cells[d.count-1].rect.bottom;
    c.FillRect(b.right-.5f, GridTop, b.right+.5f, bottom, border);
    c.FillRect(b.left, bottom-.5f, b.right, bottom+.5f, border);
}

void TodoPage::PaintGrid(SettingsCanvas& c, PageBounds b) const {
    if (period_ == Period::Month) return PaintDates(c, b);
    const auto& d = *data_;
    const Palette p;
    const ColorF border(0xE7E7EA);
    const float top = d.fixedBottom, end = top + 24*Hour;
    for (size_t i = 0; i < d.count; ++i) {
        const auto r = d.cells[i].rect;
        if (d.count > 1 && d.days[i].date == selected_) c.FillRect(r.left, top, r.right, end, ColorF(0xF8FAFF));
        c.FillRect(r.left-.5f, top, r.left+.5f, end, border);
    }
    c.FillRect(b.right-.5f, top, b.right+.5f, end, border);
    for (int hour = 0; hour < 24; ++hour) {
        const float y = top + Hour * hour;
        if (y + Hour < b.scroll + top || y > b.scroll + b.height) continue;
        c.Text((TwoDigits(hour)+L":00").c_str(), c.wallpaperLabel.Get(), b.left, y+1, b.left+Gutter-4, y+21, p.tertiary);
        c.FillRect(b.left+Gutter, y-.5f, b.right, y+.5f, border);
    }
    c.FillRect(b.left+Gutter, end-.5f, b.right, end+.5f, border);
}

void TodoPage::PaintTask(SettingsCanvas& c, const Item& item) const {
    const auto& task = data_->tasks.Snapshot().tasks[item.index];
    const auto r = item.rect;
    const Palette p;
    const bool timed = item.action == Action::Timed;
    const bool chip = item.action == Action::Chip || timed;
    const float w = r.right - r.left;
    const float cy = timed ? std::min(r.top + 12, (r.top + r.bottom)/2) : (r.top + r.bottom) / 2;
    const float cx = r.left + (chip ? 9.f : 17.f);
    const auto rgb = platform::windows::TodoColorRgb(task.color);
    const ColorF tag(rgb ? rgb : 0x7799DB);
    if (chip) {
        auto fill = tag;
        fill.a = task.completed ? .13f : .32f;
        c.FillRoundRect(r.left, r.top, r.right, r.bottom, 4, fill);
        if (w < 36) {
            c.Text(platform::windows::TodoWide(task.title).c_str(), c.centered.Get(), r.left, r.top, r.right, r.bottom, p.text);
            return;
        }
    }
    if (task.projected) {
        c.Text(L"↻", c.centered.Get(), cx-8, r.top, cx+8, r.bottom, p.secondary);
    } else {
        const float size = chip ? 4.5f : 7.f;
        const auto check = task.completed ? D2D1_COLOR_F(ColorF(0xC7C8CC)) : rgb ? D2D1_COLOR_F(tag) : p.secondary;
        if (task.completed) {
            c.FillRoundRect(cx-size, cy-size, cx+size, cy+size, size*.48f, check);
            c.SetBrush(p.white);
            const auto mid = Point2F(cx-size*.14f, cy+size*.46f);
            c.target->DrawLine(Point2F(cx-size*.62f, cy), mid, c.brush.Get(), 1.35f);
            c.target->DrawLine(mid, Point2F(cx+size*.62f, cy-size*.45f), c.brush.Get(), 1.35f);
        } else c.DrawRoundRect(cx-size, cy-size, cx+size, cy+size, size*.48f, check, 1.25f);
    }
    const auto title = platform::windows::TodoWide(task.title);
    const auto color = task.completed ? p.tertiary : p.text;
    std::wstring when;
    if (!chip && task.day) when = DayName(*task.day, today_, language_);
    if (task.schedule && (chip ? w >= 110 : w >= 295)) {
        const auto start = data_->port.time->ToLocal(task.schedule->startAt);
        const auto end = data_->port.time->ToLocal(task.schedule->endAt);
        if (start && end && (start->hour || start->minute || end->hour || end->minute)) {
            if (!when.empty()) when += L"  ";
            if (timed && item.day && start->date < *item.day) {
                when += end->date == *item.day ? L"↳" + TwoDigits(end->hour) + L":" + TwoDigits(end->minute) : L"↳";
            } else when += TwoDigits(start->hour) + L":" + TwoDigits(start->minute);
        }
    }
    const float end = r.right - (chip ? 4.f : 10.f);
    const float labelWidth = when.empty() ? 0.f : chip ? static_cast<float>(when.size())*7.f+2 :
        static_cast<float>(when.size())*7.6f+12;
    if (chip) {
        c.Text(title.c_str(), c.semibold.Get(), r.left+18, cy-10, end-labelWidth, cy+10, color);
        c.Text(when.c_str(), c.wallpaperLabel.Get(), end-labelWidth, cy-10, end, cy+10, p.secondary);
    } else {
        c.Text(title.c_str(), c.semibold.Get(), r.left+34, r.top, end-labelWidth-5, r.bottom, color);
        c.Text(when.c_str(), c.detail.Get(), end-labelWidth, r.top, end, r.bottom, task.completed ? p.tertiary : p.secondary);
        if (view_ != View::List || r.top > data_->groups[task.completed ? 1 : 0].rect.top + 40)
            c.FillRect(r.left+34, r.top, end, r.top+.7f, ColorF(0xE5E5E8));
    }
}

void TodoPage::PaintItems(SettingsCanvas& c, PageBounds b, bool focused, bool pinned) const {
    const auto& d = *data_;
    const Palette p;
    const int first = pinned ? 0 : d.fixedCount;
    const int end = pinned ? d.fixedCount : static_cast<int>(d.items.size());
    const auto hover = hover_.Value(MotionValue::Clock::now());
    for (int i = first; i < end; ++i) {
        const auto& item = d.items[i];
        const auto r = item.rect;
        if (!pinned && (r.bottom <= b.scroll+d.fixedBottom || r.top >= b.scroll+b.height)) continue;
        if (i == hovered_ && hover > 0) {
            auto tint = p.selected;
            tint.a = .085f * hover;
            c.FillRoundRect(r.left, r.top, r.right, r.bottom, 6, tint);
        }
        if (item.action == Action::Task || item.action == Action::Chip || item.action == Action::Timed) PaintTask(c, item);
        if (item.action == Action::More) {
            const auto text = L"+" + std::to_wstring(d.cells[item.index].overflow);
            const float left = std::max(r.left, r.right-34);
            c.FillRoundRect(left, r.top, r.right, r.bottom, 5, ColorF(0xE9EFFD));
            c.Text(text.c_str(), c.wallpaperLabel.Get(), left, r.top, r.right, r.bottom, p.selected);
        }
        if (focused && focus_ == i) c.DrawRoundRect(r.left-1, r.top-1, r.right+1, r.bottom+1, 6, p.selected, 1.5f);
    }
}

void TodoPage::Paint(SettingsCanvas& c, PageBounds b, bool focused) {
    if (!data_) return;
    Layout(b);
    const auto& d = *data_;
    const Palette p;
    const float progress = slide_.Value(MotionValue::Clock::now());
    if (progress >= 1) outgoing_.Reset();
    const float dx = direction_ * (1-progress) * 32;
    const float dy = direction_ ? 0.f : (1-progress) * 7;
    Matrix3x2F base;
    c.target->GetTransform(&base);
    const auto pinned = base * Matrix3x2F::Translation(0, b.scroll);
    c.target->PushAxisAlignedClip(RectF(b.left-3, d.fixedBottom+b.scroll, b.right+3, b.height+b.scroll),
        D2D1_ANTIALIAS_MODE_ALIASED);
    c.target->SetTransform(base * Matrix3x2F::Translation(dx,dy));
    if (view_ == View::Calendar) PaintGrid(c, b);
    PaintGroups(c, b);
    PaintItems(c, b, focused, false);
    c.target->PopAxisAlignedClip();
    c.target->SetTransform(pinned);
    if (view_ == View::Calendar) PaintCalendarHeader(c, b);
    const auto& items = d.items;
    c.Segmented(b.left, 64, items[2].rect.right, 94,
        {ListLabel.For(language_), labels::WidgetCalendar.For(language_), MatrixLabel.For(language_)},
        static_cast<int>(view_), false, 0x746F646F);
    const auto add = items[3].rect;
    const auto hot = hovered_ == 3 ? hover_.Value(MotionValue::Clock::now()) : 0.f;
    auto button = p.selected;
    button.g -= hot*.08f;
    c.FillRoundRect(add.left, 64-hot, add.right, 94-hot, 8, d.tasks.Snapshot().writable ? button : p.tertiary);
    Plus(c, add.left+17, 79-hot, p.white);
    c.Text(NewTask.For(language_), c.button.Get(), add.left+24, 64-hot, add.right-7, 94-hot, p.white);
    PaintItems(c, b, focused, true);
    if (outgoing_) {
        const auto size = outgoing_->GetSize();
        const float x = b.left-21 - direction_*progress*24;
        c.target->DrawBitmap(outgoing_.Get(), RectF(x, transitionTop_, x+size.width, transitionTop_+size.height), 1-progress);
    }
    c.target->SetTransform(base);
}
}
