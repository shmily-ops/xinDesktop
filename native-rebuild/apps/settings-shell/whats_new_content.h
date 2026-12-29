#pragma once

#include "apps/settings-shell/general_icons.h"
#include "apps/settings-shell/settings_text.h"
#include <array>

namespace lume::remake {
struct WhatsNewSlide {
    labels::Text title;
    labels::Text description;
    GeneralIcon icon;
};

inline constexpr std::array<WhatsNewSlide, 6> WhatsNewSlides{{
    {{L"焕然一新的原生设置", L"煥然一新的原生設定", L"A refreshed native Settings"},
     {L"浏览页面更流畅，账户、语言、桌面组件与系统选项集中管理。",
      L"瀏覽頁面更流暢，帳戶、語言、桌面元件與系統選項集中管理。",
      L"Move smoothly between pages and manage accounts, language, widgets and system settings in one place."},
     GeneralIcon::Gear},
    {{L"更灵活的桌面组件", L"更靈活的桌面元件", L"More flexible desktop widgets"},
     {L"日历、待办、时钟与其他组件可独立调整外观和位置。",
      L"日曆、待辦、時鐘與其他元件可獨立調整外觀和位置。",
      L"Adjust the appearance and position of calendars, to-dos, clocks and more."},
     GeneralIcon::Computer},
    {{L"管理日历和待办", L"管理日曆和待辦", L"Calendar and to-do tools"},
     {L"在日历中查看日程，也可用清单、月历和四象限整理任务。",
      L"在日曆中查看日程，也可用清單、月曆和四象限整理任務。",
      L"Review schedules in Calendar and organize tasks with lists, a month view and a priority board."},
     GeneralIcon::Update},
    {{L"桌面材质与背景颜色", L"桌面材質與背景顏色", L"Materials and background colors"},
     {L"为支持的组件选择普通、磨砂或液态材质，并设置背景基础色。",
      L"為支援的元件選擇一般、磨砂或液態材質，並設定背景基礎色。",
      L"Choose standard, frosted or liquid materials and set a background color for supported widgets."},
     GeneralIcon::Star},
    {{L"Dock 和系统控制", L"Dock 和系統控制", L"Dock and system controls"},
     {L"从桌面快速访问常用应用、启动台与系统控制中心。",
      L"從桌面快速存取常用應用程式、啟動台與系統控制中心。",
      L"Quickly reach favorite apps, Launchpad and system controls from the desktop."},
     GeneralIcon::Computer},
    {{L"从旧版升级", L"從舊版升級", L"Upgrading from an earlier version"},
     {L"保留收纳内容、待办、Dock 图标和壁纸库。组件尺寸和材质采用新版默认值。",
      L"保留收納內容、待辦、Dock 圖示和桌布庫。元件尺寸和材質採用新版預設值。",
      L"Collections, tasks, Dock icons and wallpapers carry over. Widgets use the new default sizes and materials."},
     GeneralIcon::Update}
}};
}
