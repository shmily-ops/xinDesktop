#pragma once
#include "apps/settings-shell/settings_text.h"
#include "core/dynamic_island/compact_widgets.h"
#include <array>

namespace lume::remake {
namespace compact_widget_catalog_detail {
struct Entry {
    labels::Text name;
    int group;
};

// Keep indices aligned with the persisted compact widget IDs.
inline constexpr std::array<Entry, 31> Entries{{
    {labels::Empty, -1},
    {{L"农历", L"農曆", L"Lunar date"}, 0},
    {{L"日历", L"日曆", L"Calendar"}, 0},
    {{L"日期", L"日期", L"Date"}, 0},
    {{L"星期", L"星期", L"Weekday"}, 0},
    {{L"时钟", L"時鐘", L"Clock"}, 0},
    {{L"日进度", L"日進度", L"Day progress"}, 0},
    {{L"周进度", L"週進度", L"Week progress"}, 0},
    {{L"月进度", L"月進度", L"Month progress"}, 0},
    {{L"季进度", L"季進度", L"Quarter progress"}, 0},
    {{L"年进度", L"年進度", L"Year progress"}, 0},
    {{L"网速", L"網速", L"Network speed"}, 1},
    {{L"电源", L"電源", L"Power"}, 1},
    {{L"电量", L"電量", L"Battery"}, 1},
    {{L"处理器", L"處理器", L"Processor"}, 1},
    {{L"内存", L"記憶體", L"Memory"}, 1},
    {{L"磁盘", L"磁碟", L"Disk"}, 1},
    {{L"处理器与内存", L"處理器與記憶體", L"CPU and memory"}, 1},
    {labels::Empty, -1},
    {{L"天气情况", L"天氣狀況", L"Conditions"}, 2},
    {{L"温度范围", L"溫度範圍", L"Temperature range"}, 2},
    {{L"湿度", L"濕度", L"Humidity"}, 2},
    {{L"风速", L"風速", L"Wind speed"}, 2},
    {{L"风向", L"風向", L"Wind direction"}, 2},
    {{L"紫外线", L"紫外線", L"UV index"}, 2},
    {{L"日出日落", L"日出日落", L"Sunrise and sunset"}, 2},
    {{L"气压", L"氣壓", L"Pressure"}, 2},
    {{L"实时温度", L"即時溫度", L"Temperature"}, 2},
    {{L"能见度", L"能見度", L"Visibility"}, 2},
    {{L"体感温度", L"體感溫度", L"Feels like"}, 2},
    {{L"降水概率", L"降水機率", L"Precipitation"}, 2},
}};

inline constexpr std::array<labels::Text, 3> Groups{{
    {L"时间日期", L"時間日期", L"Time and date"},
    {L"系统", L"系統", L"System"},
    {L"天气", L"天氣", L"Weather"},
}};

static_assert(Entries.size() == dynamic_island::CompactWidgetIds.size());
}  // namespace compact_widget_catalog_detail

inline constexpr const labels::Text& CompactWidgetName(dynamic_island::CompactWidget widget) {
    const int index = static_cast<int>(widget);
    return dynamic_island::ValidCompactWidget(index)
        ? compact_widget_catalog_detail::Entries[static_cast<std::size_t>(index)].name
        : labels::Empty;
}

inline constexpr int CompactWidgetGroup(dynamic_island::CompactWidget widget) {
    const int index = static_cast<int>(widget);
    return dynamic_island::ValidCompactWidget(index)
        ? compact_widget_catalog_detail::Entries[static_cast<std::size_t>(index)].group
        : -1;
}

inline constexpr const labels::Text& CompactGroupTitle(int group) {
    return group >= 0 && group < static_cast<int>(compact_widget_catalog_detail::Groups.size())
        ? compact_widget_catalog_detail::Groups[static_cast<std::size_t>(group)]
        : labels::Empty;
}
}  // namespace lume::remake
