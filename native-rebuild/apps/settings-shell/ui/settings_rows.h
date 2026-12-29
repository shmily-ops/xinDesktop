#pragma once
#include "apps/settings-shell/ui/settings_canvas.h"
#include "apps/settings-shell/settings_text.h"
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace lume::remake {

// All dimensions and input coordinates are DIPs. Page scroll belongs to the host.
struct PageBounds {
    float left, right, height, scroll;
};

// Coordinates are in content DIPs; callers account for the scroll offset.
void PaintGroupHeading(SettingsCanvas&, labels::Text title, float left, float right, float top,
                       std::string_view language, bool showReset, bool focused, bool enabled = true);
bool HitGroupReset(float right, float top, std::string_view language, float x, float y);

// Group-relative addresses survive optional rows in earlier groups.
struct GuideAnchor {
    std::size_t group = 0, row = 0, count = 1;
};

class SettingsRows {
public:
    using Commit = std::function<bool(int)>;
    using Readout = std::wstring (*)(int);
    void Clear();
    // Reserve space for a page-specific control above the standard groups.
    void SetFirstHeading(float top);
    float FirstHeading() const { return firstHeading_; }
    bool AtTabBoundary(bool reverse) const;
    void Group(labels::Text title, std::function<bool()> reset = {});
    bool NeedsRefresh() const { return needsRefresh_; }
    void Switch(labels::Text label, bool on, Commit commit, labels::Text note = labels::Empty, bool twoLines = false);
    void Choice(labels::Text label, std::vector<std::wstring> options, int index, Commit commit);
    void Action(labels::Text label, Commit commit);
    void MultiChoice(labels::Text label, labels::Text hint, std::vector<std::wstring> options, int mask, Commit commit);
    void Time(labels::Text label, int minutes, Commit commit);
    void Interval(labels::Text label, int seconds, Commit commit);
    void CommitInterval();
    void NumericInput(labels::Text label, int value, std::function<void(float)> open);
    void Disclosure(labels::Text label, std::function<void()> open);
    void Editable(labels::Text label, labels::Text value, std::function<void(float)> open);
    void Color(labels::Text label, int rgb, Commit commit);
    void Number(labels::Text label, int min, int max, int value, int decimals,
                Commit commit, std::function<void(int)> preview);
    void Slider(labels::Text label, labels::Text low, labels::Text high, int min, int max, int step,
                int value, Commit commit, Readout readout = nullptr);
    float Bottom() const;
    D2D1_RECT_F GuideTarget(PageBounds bounds, GuideAnchor anchor) const;
    void Paint(SettingsCanvas&, PageBounds, std::string_view language, bool hasFocus) const;
    bool Hit(PageBounds bounds, float x, float y) const;
    bool Click(HWND, PageBounds, float x, float y);
    bool Drag(HWND, PageBounds, float x, bool finish);
    bool Key(HWND, PageBounds, WPARAM key, float& scroll);
    void Cancel(HWND);
    void SetError(bool error) { error_ = error ? labels::SettingsUnavailable : labels::Empty; }
    labels::Text Error() const { return error_; }
    bool Dragging() const { return drag_ >= 0; }

private:
    enum class Kind { Time, Interval, NumericInput, MultiChoice, Switch, Choice, Slider, Action, Disclosure, Color, Editable };
    struct Section {
        std::size_t first;
        labels::Text title;
        std::function<bool()> reset;
    };
    struct Row {
        Kind kind;
        float top, height;
        labels::Text label;
        int value;
        Commit commit;
        labels::Text note = labels::Empty, low = labels::Empty, high = labels::Empty;
        std::vector<std::wstring> options{};
        int min = 0, max = 1, step = 1;
        Readout readout = nullptr;
        int decimals = -1;
        std::function<void(int)> preview{};
        std::function<void()> open{};
        labels::Text detail = labels::Empty;
    };
    float NextTop() const;
    const Section* ResetBefore(int row) const;
    const Section* ResetAt(PageBounds, float x, float y) const;
    bool Reset(const Section&);
    int RowAt(PageBounds, float x, float y) const;
    bool Apply(int index, int value);
    bool Activate(HWND, PageBounds, int index, float clickX = -1);
    void FocusInterval(int index, int part);
    bool IntervalKey(WPARAM key);
    // A heading shares its first row's index. Keep the existing row indices
    // and arrow-key traversal intact, and include heading actions in Tab order.
    std::vector<Section> sections_;
    std::vector<Row> rows_;
    float firstHeading_ = 64.5f;
    unsigned generation_ = 0;
    mutable std::string menuLanguage_ = "zh-CN";
    int focus_ = -1, drag_ = -1, draft_ = 0;
    // One edit spans all three fields; never persist an intermediate zero.
    int intervalPart_ = -1, digits_ = 0;
    bool focusReset_ = false, needsRefresh_ = false;
    labels::Text error_ = labels::Empty;
};
}
