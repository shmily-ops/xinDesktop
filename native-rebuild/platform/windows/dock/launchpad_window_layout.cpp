#include "platform/windows/dock/launchpad_window_impl.h"

namespace lume::platform::windows {

LaunchpadWindow::Layout LaunchpadWindow::LayoutFor(float width, float height, bool collection,int iconScale, bool maximized) {
    Layout layout;
    layout.iconSide = (maximized ? 88.f : IconSize) * std::clamp(iconScale, 50, 120) / 100.f;
    layout.width = width;
    layout.height = height;
    if (collection) {
        // The collection replaces the grid while the launchpad remains as a
        // full-window blurred backdrop.
        layout.columns = 3;
        layout.rows = 3;
        layout.panel = {0, 0, width, height};
        layout.back = {22, 20, 38, 38};
        layout.search = LayoutFor(width, height, false, iconScale, maximized).search;
        layout.search.x = std::max(layout.search.x, layout.back.x + layout.back.width + 16);
        layout.search.width = std::min(layout.search.width, width - layout.search.x - 36);
        layout.add = {-1000, -1000, 0, 0};
        layout.maximize = {-1000, -1000, 0, 0};
        const float gridTop = std::max(74.f, layout.search.y + layout.search.height + 12);
        layout.grid = {width * .12f, gridTop, width * .76f, std::max(120.f, height - gridTop - 100)};
        layout.page = {width / 2 - 50, height - 82, 100, 28};
        layout.previous = {layout.page.x - 46, layout.page.y - 1, 30, 30};
        layout.next = {layout.page.x + 116, layout.page.y - 1, 30, 30};
        const float icon=layout.iconSide;
        layout.columns=std::clamp(static_cast<int>(layout.grid.width/(icon+32)),1,3);
        layout.rows=std::clamp(static_cast<int>(layout.grid.height/(icon+38)),1,3);
        return layout;
    }
    layout.panel = {0, 0, width, height};
    layout.columns = dock::Columns;
    layout.rows = dock::Rows;
    // The maximize button sits alone at the top right; the search field and
    // add button stay centred and keep clear of it.
    const float addSize = 38, maxSize = 34;
    const float reserve = MaximizeAvailable ? 2 * (maxSize + 24) : 0.f;
    const float searchWidth = std::max(160.f, std::min(maximized ? 320.f : 640.f, width - 96 - addSize - 12 - reserve));
    const float left = maximized ? (width - searchWidth) / 2 : (width - searchWidth - 12 - addSize) / 2;
    const float top = 0.f;
    layout.back = {left, 23 + top, 38, 38};
    layout.search = {left, 24 + top, searchWidth, 36};
    layout.add = {left + searchWidth + 12, 23 + top, addSize, addSize};
    layout.maximize = MaximizeAvailable ? WidgetRect{width - maxSize - 22, 25 + top, maxSize, maxSize} : WidgetRect{-1000, -1000, 0, 0};
    if (maximized) {
        const float side = std::max(36.f, width * .10f);
        const float bottom = std::clamp(height * .14f, 96.f, 144.f);
        layout.grid = {side, 84, width - 2 * side, std::max(60.f, height - 84 - bottom - 42)};
        layout.page = {width / 2 - 50, height - bottom - 30, 100, 30};
        layout.previous = {width / 2 - 96, layout.page.y, 30, 30};
        layout.next = {width / 2 + 66, layout.page.y, 30, 30};
        const float icon=layout.iconSide;
        layout.columns=std::clamp(static_cast<int>(layout.grid.width/(icon+32)),1,dock::Columns);
        layout.rows=std::clamp(static_cast<int>(layout.grid.height/(icon+64)),1,MaximizedRows);
        return layout;
    }
    layout.grid = {36, 80, width - 72, std::max(60.f, height - 80 - 56)};
    layout.page = {width / 2 - 50, height - 46, 100, 30};
    layout.previous = {width / 2 - 96, height - 46, 30, 30};
    layout.next = {width / 2 + 66, height - 46, 30, 30};
    const float icon=IconSize*static_cast<float>(std::clamp(iconScale,50,120))/100;
    layout.columns=std::clamp(static_cast<int>(layout.grid.width/(icon+32)),1,dock::Columns);
    layout.rows=std::clamp(static_cast<int>(layout.grid.height/(icon+38)),1,dock::Rows);
    return layout;
}
LaunchpadWindow::Layout LaunchpadWindow::MaximizedLayoutFor(RECT screen, unsigned dpi,
                                                           bool collection, int iconScale) {
    const float unit = 96.f / std::max(1u, dpi);
    return LayoutFor((screen.right - screen.left) * unit, (screen.bottom - screen.top) * unit,
                     collection, iconScale, true);
}
WidgetRect LaunchpadWindow::Cell(const Layout& layout, int index) {
    const int columns = std::max(1, layout.columns);
    const int rows = std::max(1, layout.rows);
    const float width = layout.grid.width / columns, height = layout.grid.height / rows;
    return {layout.grid.x + static_cast<float>(index % columns) * width,
            layout.grid.y + static_cast<float>(index / columns) * height, width, height};
}
LaunchpadWindow::Layout LaunchpadWindow::PopupLayoutFor(float width, float height) {
    auto layout = LayoutFor(width, height, true);
    layout.dots = false;
    layout.columns=3;layout.rows=3;
    layout.back = {-1000, -1000, 0, 0};
    layout.search = {24, 16, width - 48, 32};
    layout.grid = {18, 60, width - 36, height - 108};
    layout.page = {width / 2 - 50, height - 40, 100, 28};
    layout.previous = {layout.page.x - 46, layout.page.y, 30, 28};
    layout.next = {layout.page.x + 116, layout.page.y, 30, 28};
    return layout;
}
WidgetRect LaunchpadWindow::PagerDot(const Layout& layout, int page, int pages, int targetPage) {
    if (!layout.dots || pages < 2 || targetPage < 0 || targetPage >= pages) return {};
    constexpr int visible = 9;
    const int count = std::min(visible, pages);
    const int first = std::clamp(page - visible / 2, 0, std::max(0, pages - visible));
    if (targetPage < first || targetPage >= first + count) return {};
    constexpr float step = 20;
    const float center = layout.page.x + layout.page.width / 2;
    return {center - count * step / 2 + (targetPage - first) * step,
            layout.page.y + (layout.page.height - 24) / 2, step, 24};
}
LaunchpadWindow::HitResult LaunchpadWindow::Hit(const Layout& layout, std::size_t itemsOnPage, int page, int pages,
                                                float x, float y, bool collection) {
    if (collection) {
        if (Inside(layout.back, x, y)) return {HitKind::Back, -1};
    } else if (Inside(layout.add, x, y)) return {HitKind::Add, -1};
    if constexpr (MaximizeAvailable) {
        if (!collection && Inside(layout.maximize, x, y)) return {HitKind::Maximize, -1};
    }
    if (layout.dots) {
        const int first = std::clamp(page - 4, 0, std::max(0, pages - 9));
        for (int i = first; i < first + std::min(9, pages); ++i)
            if (Inside(PagerDot(layout, page, pages, i), x, y)) return {HitKind::Page, i};
    } else {
        if (pages > 1 && page > 0 && Inside(layout.previous, x, y)) return {HitKind::Previous, -1};
        if (pages > 1 && page + 1 < pages && Inside(layout.next, x, y)) return {HitKind::Next, -1};
    }
    for (std::size_t i = 0; i < itemsOnPage; ++i) {
        const auto cell = Cell(layout, static_cast<int>(i));
        const float icon = std::max(1.f, std::min({layout.iconSide, cell.width - 20, cell.height - LabelHeight - 14}));
        // Keep empty space between tiles available for restoring the panel.
        if (InsideTile(cell, icon, x, y)) return {HitKind::Item, static_cast<int>(i)};
    }
    return {};
}

}  // namespace lume::platform::windows

