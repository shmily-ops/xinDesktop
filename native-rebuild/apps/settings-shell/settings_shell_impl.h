#pragma once
#include "apps/settings-shell/settings_notice.h"
#include "apps/settings-shell/about_info.h"
#include "apps/settings-shell/ui/settings_canvas.h"
#include "apps/settings-shell/ui/settings_rows.h"
#include "apps/settings-shell/ui/navigation.h"
#include "apps/settings-shell/ui/guided_tour.h"
#include "apps/settings-shell/ui/choice_menu.h"
#include "apps/settings-shell/ui/context_menu.h"
#include "platform/windows/control_center/status_strip.h"
#include "platform/windows/dock/dock_text.h"
#include "platform/windows/dock/frame_clock.h"
#include "platform/windows/thread_util.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "apps/settings-shell/island/island_page.h"
#include "apps/settings-shell/island/island_todos.h"
#include "apps/settings-shell/island/island_features_page.h"
#include "apps/shell/dynamic_island_session.h"
#include "apps/settings-shell/island/island_widgets_page.h"
#include "apps/settings-shell/dock/dock_page.h"
#include "apps/settings-shell/dock/dock_quick_editor.h"
#include "apps/settings-shell/desktop_icons/desktop_icons_page.h"
#include "apps/settings-shell/taskbar/taskbar_page.h"
#include "apps/settings-shell/material/material_page.h"
#include "apps/settings-shell/performance/performance_page.h"
#include "apps/settings-shell/performance/local_probe.h"
#include "apps/settings-shell/todos/todo_page.h"
#include "apps/settings-shell/widgets/time_widget_controller.h"
#include "apps/settings-shell/widgets/time_widget_page.h"
#include "apps/settings-shell/widgets/desktop_widget_catalog_page.h"
#include "apps/settings-shell/widgets/desktop_widget_controller.h"
#include "apps/settings-shell/widgets/desktop_widget_page.h"
#include "apps/settings-shell/widgets/location_page.h"
#include "apps/settings-shell/widgets/widget_popover.h"
#include "apps/settings-shell/widgets/organizer_quick_editor.h"
#include "platform/windows/calendar/todo_sheet_window.h"
#include "apps/settings-shell/wallpaper/legacy_library.h"
#include "apps/settings-shell/wallpaper/wallpaper_page.h"
#include "apps/settings-shell/wallpaper/wallpaper_settings_page.h"
#include "apps/settings-shell/wallpaper/wallpaper_window.h"
#include "apps/settings-shell/ui/window_corners.h"
#include "apps/settings-shell/ui/search_surface.h"
#include "apps/settings-shell/ui/inline_name_editor.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "apps/settings-shell/general_icons.h"
#include "apps/settings-shell/user_storage_page.h"
#include "apps/settings-shell/upgrade_profile.h"
#include "apps/settings-shell/user_storage.h"
#include "apps/settings-shell/upgrade_startup.h"
#include "platform/windows/application_settings/application_settings_ports.h"
#include "apps/settings-shell/resource.h"
#include "apps/settings-shell/settings_tray.h"
#include "platform/windows/application_settings/startup_task.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/shell_activation.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include "apps/settings-shell/settings_text.h"
#include "apps/shell/application_settings_session.h"
#include "core/application_settings/json_codec.h"
#include "platform/windows/lume_resource.h"
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wincrypt.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "platform/windows/text_util.h"
#include "core/organizer/organizer_model.h"

#ifdef _MSC_VER
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace lume::remake::settings_shell_detail {
using Microsoft::WRL::ComPtr;
using lume::remake::GeneralIcon;
using lume::remake::DrawGeneralIcon;
using lume::remake::SettingsTray;
using lume::remake::Page;
using lume::remake::NoticeKind;
using Tour = lume::remake::GuidedTour;
using Widget = lume::remake::DesktopWidgetComponent;
using lume::remake::Palette;
using lume::remake::MotionValue;
namespace labels = lume::remake::labels;
using labels::GeneralTitles;
using labels::LanguageCodes;
using labels::LanguageNames;

constexpr wchar_t WindowClassName[] = L"Lume.Remake.SettingsShell";
constexpr wchar_t WindowTitle[] = L"ice";
constexpr wchar_t StartupName[] = L"Lume";
constexpr UINT ApplicationSettingsMessage = WM_APP + 0x343;
constexpr UINT IslandChangedMessage = WM_APP + 0x346;
constexpr UINT OpenPageMessage = WM_APP + 0x347;
constexpr UINT WallpaperChangedMessage = WM_APP + 0x348;
constexpr UINT WallpaperImageMessage = WM_APP + 0x349;
constexpr UINT DockChangedMessage = WM_APP + 0x34a;
constexpr UINT TaskbarChangedMessage = WM_APP + 0x34b;
constexpr UINT WidgetChangedMessage = WM_APP + 0x34c;
constexpr UINT OpenWidgetMessage = WM_APP + 0x34d;
constexpr UINT OpenLocationMessage = WM_APP + 0x34e;
constexpr UINT ShowIntroductionMessage = WM_APP + 0x34f;
constexpr UINT IslandMediaMessage = WM_APP + 0x350;
constexpr UINT WidgetMediaMessage = WM_APP + 0x351;
constexpr UINT FitMaximizedMessage = WM_APP + 0x353;
constexpr UINT DesktopIconsChangedMessage = WM_APP + 0x354;
constexpr UINT AnimationFrameMessage = WM_APP + 0x355;
static_assert([] {
    constexpr std::array<UINT_PTR, 6> timers{SettingsTray::Retry, lume::remake::LocalProbe::Timer,
        lume::remake::WallpaperPlaylist::Timer,
        lume::remake::TodoPage::DayTimer,
        lume::remake::DesktopWidgetController::MusicTimer, lume::remake::WallpaperPage::SettleTimer};
    for (std::size_t i = 0; i < timers.size(); ++i)
        for (std::size_t j = i + 1; j < timers.size(); ++j)
            if (timers[i] == timers[j]) return false;
    return true;
}(), "Settings window timer IDs must be unique");
constexpr wchar_t WindowMutex[] = L"Local\\Lume.Remake.Settings.v1";
constexpr float SidebarWidth = 231.0f;
constexpr float ToolbarHeight = 52.0f;
constexpr float DefaultWindowWidth = 740.0f;
constexpr float DefaultWindowHeight = 690.0f;
constexpr float SearchTop = 62.0f;
constexpr float SearchHeight = 28.0f;
constexpr UINT_PTR WallpaperSearchId = 2;
constexpr int WallpaperQueryLimit = 256;
constexpr float SidebarRowHeight = 32.0f;
constexpr float ContentPadding = 20.0f;

constexpr float GeneralTop = 64.5f;
constexpr float GeneralRowHeight = 44.f;
constexpr float GeneralHeroHeight = 124.f;
constexpr float GeneralGroupGap = 16.f;
constexpr float GeneralHeadingHeight = 25.f;
constexpr float GeneralRowsTop = GeneralTop + GeneralHeroHeight + 10.5f;
constexpr float GeneralOptionsHeadingTop = GeneralRowsTop + GeneralRowHeight + GeneralGroupGap;
constexpr float GeneralOptionsTop = GeneralOptionsHeadingTop + GeneralHeadingHeight;
constexpr float GeneralPreferenceRowHeight = GeneralRowHeight;
constexpr float GeneralDetailRowHeight = GeneralRowHeight;
constexpr float GeneralStartupTop = GeneralOptionsTop + GeneralPreferenceRowHeight;
constexpr float GeneralStartupHeight = GeneralPreferenceRowHeight;
constexpr float GeneralLocationTop = GeneralStartupTop + GeneralStartupHeight;
constexpr float GeneralOptionsBottom = GeneralLocationTop + GeneralPreferenceRowHeight;
constexpr float AboutComputerIconSize = 62.0f;
constexpr float AboutDeviceCardHeight = AboutComputerIconSize + 32.0f;
constexpr float AboutRowHeight = 39.0f;
constexpr float AboutDeviceRowsTop = GeneralTop + AboutDeviceCardHeight + 10.5f;
constexpr float AboutSystemHeadingTop = AboutDeviceRowsTop + 4.0f * AboutRowHeight + 16.0f;
constexpr float AboutSystemRowsTop = AboutSystemHeadingTop + 25.0f;
inline lume::remake::UpgradeProfileResult upgradeProfile;
inline lume::remake::UserStorage userStorage;
inline std::filesystem::path privateSettings;
inline lume::platform::windows::LegacyProfileRoots legacyRoots;
inline std::string startupUpgradeError;

inline std::filesystem::path PrivateSettingsDirectory() {
    PWSTR localAppData = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &localAppData)) ||
        !localAppData) return {};
    const std::filesystem::path settingsPath =
        std::filesystem::path(localAppData) / L"LumeRemake" / L"Settings";
    CoTaskMemFree(localAppData);
    std::error_code error;
    std::filesystem::create_directories(settingsPath, error);
    if (error) return {};
    return settingsPath;
}

inline std::string RemakeSettingsPreferencesPath(const wchar_t* file) {
    return (userStorage.Directory(false) / file).u8string();
}

inline std::filesystem::path ExecutableDirectory() {
    std::wstring executable(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) return {};
    executable.resize(length);
    return std::filesystem::path(executable).parent_path();
}

inline float DipToPixel(float value, UINT dpi) {
    return value * static_cast<float>(dpi) / 96.0f;
}

inline HRESULT ChangeStorageFolder(HWND owner, bool wallpaper, const std::filesystem::path& initial,
                            std::string_view language) {
    static constexpr labels::Text dataTitle{L"选择存放 Data 文件夹的位置", L"選擇存放 Data 資料夾的位置",
        L"Choose where to store the Data folder"};
    static constexpr labels::Text mediaTitle{L"选择存放 Wallpapers 文件夹的位置", L"選擇存放 Wallpapers 資料夾的位置",
        L"Choose where to store the Wallpapers folder"};
    ComPtr<IFileOpenDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) return hr;
    DWORD flags = 0;
    if (FAILED(hr = dialog->GetOptions(&flags))) return hr;
    if (FAILED(hr = dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
            FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT))) return hr;
    dialog->SetTitle((wallpaper ? mediaTitle : dataTitle).For(language));
    ComPtr<IShellItem> start;
    if (!initial.empty() && SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&start))))
        dialog->SetFolder(start.Get());
    if (FAILED(hr = dialog->Show(owner))) return hr;
    if (!IsWindow(owner)) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
    ComPtr<IShellItem> chosen;
    if (FAILED(hr = dialog->GetResult(&chosen))) return hr;
    PWSTR selected = nullptr;
    if (FAILED(hr = chosen->GetDisplayName(SIGDN_FILESYSPATH, &selected))) return hr;
    const std::filesystem::path parent(selected);
    CoTaskMemFree(selected);
    return userStorage.SetDirectory(wallpaper,parent) ? S_OK : E_FAIL;
}

inline int DipToPixelInt(float value, UINT dpi) {
    return static_cast<int>(std::lround(DipToPixel(value, dpi)));
}

class SettingsShell final {
public:
    explicit SettingsShell(HINSTANCE instance) : instance_(instance) {}
    ~SettingsShell() {
        // Restore Explorer's icon visibility before the settings shell goes away.
        if (desktopIcons_) desktopIcons_->Shutdown();
        if (applicationSettings_) {
            applicationSettings_->Shutdown();
            applicationSettings_->FlushPreferences();
            applicationSettings_->JoinShutdown();
        }
        if (searchFont_) DeleteObject(searchFont_);
        if (searchBrush_) DeleteObject(searchBrush_);
    }

    int Run(int showCommand, bool trayOnly) {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        windowClass.lpfnWndProc = WindowProc;
        windowClass.hInstance = instance_;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_LUME_APP));
        windowClass.hbrBackground = nullptr;
        windowClass.lpszClassName = WindowClassName;
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return 1;

        RECT workArea{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        const UINT dpi = GetDpiForSystem();
        const float scale = static_cast<float>(dpi) / 96.0f;
        const float workHeightDip = static_cast<float>(workArea.bottom - workArea.top) / scale;
        const int width = static_cast<int>(DefaultWindowWidth * scale);
        const float heightDip = std::max(420.0f, std::min(DefaultWindowHeight, workHeightDip - 60.0f));
        const int height = static_cast<int>(heightDip * scale);
        const int left = workArea.left + (workArea.right - workArea.left - width) / 2;
        const int top = std::max(workArea.top,
            workArea.top + (workArea.bottom - workArea.top - height) / 2 - static_cast<int>(20.0f * scale));

        hwnd_ = CreateWindowExW(
            WS_EX_APPWINDOW | WS_EX_LAYERED,
            WindowClassName,
            WindowTitle,
            WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
            left, top, width, height,
            nullptr, nullptr, instance_, this);
        if (!hwnd_) return 1;
        lume::platform::windows::diag::StartHangWatch(hwnd_);

        tray_.Attach(hwnd_);
        if (!trayOnly && showCommand != SW_HIDE) {
            ShowWindow(hwnd_, SW_SHOWNORMAL);
            UpdateWindow(hwnd_);
        }
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (message.message == WM_KEYDOWN && message.wParam == VK_F9 &&
                (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000) &&
                (message.hwnd == hwnd_ || IsChild(hwnd_, message.hwnd))) {
                if (!(message.lParam & (1 << 30))) probe_.Start(hwnd_, privateSettings);
                continue;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return static_cast<int>(message.wParam);
    }

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        SettingsShell* self = reinterpret_cast<SettingsShell*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = static_cast<SettingsShell*>(create->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
        return self->HandleMessage(message, wParam, lParam);
    }

    void OpenSettings() {
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        else if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOW);
        lume::platform::windows::ForegroundLease::TakeForeground(GetLastActivePopup(hwnd_));
    }

    void QueueMaximizedFit() {
        // Wait for the shell to finish an AppBar change or a monitor move.
        // Recheck the state on dispatch: the user may already have restored.
        if (!maximizedFitPending_ && IsZoomed(hwnd_) && !IsIconic(hwnd_) && IsWindowVisible(hwnd_))
            maximizedFitPending_ = PostMessageW(hwnd_, FitMaximizedMessage, 0, 0) != FALSE;
    }

    void FitMaximizedWindow() {
        MONITORINFO info{sizeof(info)};
        RECT bounds{};
        if (!IsZoomed(hwnd_) || IsIconic(hwnd_) || !IsWindowVisible(hwnd_) ||
            !GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &info) ||
            IsRectEmpty(&info.rcWork) || !GetWindowRect(hwnd_, &bounds) || EqualRect(&bounds, &info.rcWork)) return;
        const auto& work = info.rcWork;
        SetWindowPos(hwnd_, nullptr, work.left, work.top, work.right - work.left, work.bottom - work.top,
                     SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
    }

    void QueueIntroduction() {
        if (!tour_.Active() && tourPending_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_))
            PostMessageW(hwnd_,ShowIntroductionMessage,0,0);
    }

    bool ConfirmNotice(NoticeKind kind, const RECT* anchor = nullptr) {
        if (noticeOpen_ || tour_.Active() || !IsWindowEnabled(hwnd_)) return false;
        noticeOpen_ = true;
        InvalidateRect(hwnd_,nullptr,FALSE);
        const bool accepted = lume::remake::ShowSettingsNotice(hwnd_,textRenderingLanguage_,kind,{},anchor);
        noticeOpen_ = false;
        if (!IsWindow(hwnd_)) return false;
        InvalidateRect(hwnd_,nullptr,FALSE);
        return accepted;
    }

    bool PreviewOnly() const {
        return tour_.Active() && tour_.Anchor().group > 0 &&
            ((tour_.Current()==Page::Island && !island_.Enabled()) ||
             (tour_.Current()==Page::Dock && !dock_.Enabled()));
    }

    bool TourSearch() const {
        return tour_.Active() && tour_.Current()==Page::Wallpaper &&
               tour_.Anchor().group==0 && tour_.Anchor().row==1;
    }

    void VisitTourStep() {
        if (wallpaperSearchEdit_ && GetFocus()==wallpaperSearchEdit_) SetFocus(hwnd_);
        const Page destination = tour_.Current();
        if (activePage_ && navigation_.Current() != destination) activePage_->SetGuidePreview(false);
        if (destination == Page::Guide) {
            if (navigation_.Visit(Page::Guide)) ShowPage();
        } else {
            SelectItem(destination);
            if (activePage_) activePage_->SetGuidePreview((tour_.Anchor().group > 0 && (destination == Page::Island || destination == Page::Dock)));
            if (destination == Page::Wallpaper) {
                const auto anchor = tour_.Anchor();
                if (!anchor.group && anchor.row == 2) {
                    pageScroll_=0;
                    wallpaperPage_.ViewportChanged();
                }
                if (wallpaperSearchEdit_) ShowWindow(wallpaperSearchEdit_,SW_HIDE);
            }
        }
        RefreshPage();
        tourScrollFrom_ = pageScroll_;
    }

    void StartTour(bool automatic = false) {
        if (!IsWindowEnabled(hwnd_) || !IsWindowVisible(hwnd_) || IsIconic(hwnd_)) return;
        tourPending_ = false;
        SetFocus(hwnd_);
        nameEditor_.Cancel();
        if (!searchText_.empty()) SetWindowTextW(searchEdit_,L"");
        sidebarScroll_ = 0;
        locationNotice_ = languagePopupOpen_ = false;
        focusedRow_ = -1;
        FinishPageTransition();
        tour_.Start(animationsEnabled_,automatic);
        ShowWindow(searchEdit_,SW_HIDE);
        VisitTourStep();
    }

    void EndTour(bool returnToLibrary = true) {
        tour_.End();
        if (activePage_) activePage_->SetGuidePreview(false);
        if (returnToLibrary && navigation_.Current()==Page::Guide) SelectItem(Page::Wallpaper);
        pageScroll_ = std::min(pageScroll_,MaxPageScroll());
        ShowWindow(searchEdit_,SW_SHOWNA);
        if (wallpaperSearchEdit_) ShowWindow(wallpaperSearchEdit_,SW_SHOWNA);
        InvalidateRect(hwnd_,nullptr,FALSE);
    }

    void TourAction(Tour::Action action) {
        if (action == Tour::Action::None) {
            InvalidateRect(hwnd_,nullptr,FALSE);
            return;
        }
        tour_.Move(action,animationsEnabled_);
        if (tour_.Active()) VisitTourStep();
        else EndTour();
    }

    D2D1_RECT_F TourTarget() const {
        const auto b = Bounds();
        const auto anchor = tour_.Anchor();
        if (tour_.Current() == Page::General) {
            if (!anchor.row) return D2D1::RectF(b.left,GeneralRowsTop-b.scroll,b.right,
                GeneralRowsTop+GeneralRowHeight-b.scroll);
            const float tops[]{0,GeneralOptionsTop,GeneralStartupTop,GeneralLocationTop,MaterialEntryTop(),UserDataEntryTop()};
            const float top = tops[anchor.row]-b.scroll;
            return D2D1::RectF(b.left,top,b.right,top+(anchor.row >= 4 ? GeneralDetailRowHeight : GeneralPreferenceRowHeight));
        }
        if (!activePage_) return {};
        auto r = activePage_->GuideTarget(b,anchor);
        if (activePage_ == &wallpaperPage_) {
            const float limit = b.height - Tour::CardHeight(b.height) - 32.f;
            if (r.top < Tour::CardHeight(b.height)+32 && r.bottom > limit) r.bottom = limit;
            r.left += SidebarDip();
            r.right += SidebarDip();
        }
        return r;
    }

    void TourClick(float x,float y) {
        tour_.Pointer(x,y);
        const float sidebar = SidebarDip();
        if (x < sidebar) {
            auto item = SidebarItemAt(y);
            if (item == Page::Guide) StartTour();
            else if (item && tour_.Jump(*item,animationsEnabled_)) VisitTourStep();
            else if (item) SelectItem(*item);
            return;
        }
        const auto action = tour_.Hit(x,y);
        if (action != Tour::Action::Target) { TourAction(action); return; }
        // Only a real click in the highlighted control reaches the page.
        // Next/Back use navigation alone and never toggle a setting.
        if (PreviewOnly()) { TourAction(Tour::Action::Enable); return; }
        if (tour_.Current()==Page::General) {
            const int row = ContentRowAt(x,y);
            if (row==7) {
                tour_.Jump(Page::Materials,animationsEnabled_);
                VisitTourStep();
            } else if (row>=0) {
                if (row!=5) EndTour();
                ActivateContentRow(row);
            }
        } else if (activePage_) {
            if (TourSearch() && HitWallpaperSearch(x,y)) {
                ShowWindow(wallpaperSearchEdit_,SW_SHOWNA);
                SetFocus(wallpaperSearchEdit_);
                return;
            }
            const float localX=activePage_==&wallpaperPage_ ? x-sidebar : x;
            if (activePage_->Hit(Bounds(),localX,y)) activePage_->Click(hwnd_,Bounds(),localX,y);
            RefreshPage();
        }
    }

    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
        wallpaperWindow_.OnMessage(hwnd_, message, wParam, lParam);
        if (tray_.taskbarCreated && message == tray_.taskbarCreated) {
            tray_.Attach(hwnd_);
            return 0;
        }
        switch (message) {
        case IslandMediaMessage:
            island_.UpdateMusic();
            return 0;
        case WidgetMediaMessage:
            desktopWidgets_.UpdateMusic();
            return 0;
        case ShowIntroductionMessage:
            if (tour_.Active() || !IsWindowVisible(hwnd_) || IsIconic(hwnd_)) return 0;
            if (tourPending_ && navigation_.Current()==Page::Wallpaper) StartTour(true);
            return 0;
        case SettingsTray::Open:
            OpenSettings();
            return 0;
        case SettingsTray::Notify:
            if (IsWindowEnabled(hwnd_))
                tray_.HandleEvent(hwnd_, lParam, Tr(labels::TrayOpen), Tr(labels::TrayQuit));
            else OpenSettings();
            return 0;
        case WM_TIMECHANGE:
            if (todoPage_.Visible()) {
                todoPage_.RefreshClock();
                RefreshPage();
            }
            break;
        case AnimationFrameMessage:
            if (!animationClock_.Matches(wParam)) return 0;
            animationClock_.Consumed();
            wallpaperWindow_.Tick(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            // Paint synchronously so frameTime_ is fresh before deciding
            // whether the next display refresh is still needed.
            UpdateWindow(hwnd_);
            UpdateAnimationTimer();
            return 0;
        case WM_TIMER:
            if (wParam == lume::remake::LocalProbe::Timer) { probe_.Tick(hwnd_); return 0; }
            if (wParam == lume::remake::TodoPage::DayTimer) {
                if (todoPage_.Visible()) {
                    todoPage_.RefreshClock();
                    RefreshPage();
                }
                return 0;
            }
            if (wParam == lume::remake::DesktopWidgetController::MusicTimer) {
                desktopWidgets_.UpdateMusic();
                return 0;
            }
            if (wParam == lume::remake::WallpaperPlaylist::Timer) {
                wallpaperPlaylist_.Tick();
                return 0;
            }
            if (wParam == lume::remake::WallpaperPage::SettleTimer) {
                wallpaperPage_.Settled();
                return 0;
            }
            if (wParam == SettingsTray::Retry) {
                tray_.Attach(hwnd_);
                return 0;
            }
            break;
        case WM_CLOSE:
            if (tour_.Active()) EndTour();
            nameEditor_.Cancel();
            locationNotice_ = false;
            if (activePage_) activePage_->Cancel(hwnd_);
            if (tray_.Available()) {
                languagePopupOpen_ = false;
                ShowWindow(hwnd_, SW_HIDE);
                UpdateAnimationTimer();
            } else DestroyWindow(hwnd_);
            return 0;
        case WM_ENDSESSION:
            if (wParam) DestroyWindow(hwnd_);
            return 0;
        case WM_CREATE:
            return Initialize() ? 0 : -1;
        case WM_NCCALCSIZE:
            return 0;
        case WM_GETMINMAXINFO: {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
            const UINT dpi = GetDpiForWindow(hwnd_);
            limits->ptMinTrackSize.x = DipToPixelInt(680.0f, dpi);
            limits->ptMinTrackSize.y = DipToPixelInt(420.0f, dpi);
            // WM_NCCALCSIZE makes the whole frame client content. Windows'
            // default maximized overhang would put our buttons under an AppBar.
            MONITORINFO info{sizeof(info)};
            if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &info) && !IsRectEmpty(&info.rcWork)) {
                const auto& work = info.rcWork;
                limits->ptMaxPosition = {work.left - info.rcMonitor.left, work.top - info.rcMonitor.top};
                limits->ptMaxSize = {work.right - work.left, work.bottom - work.top};
                limits->ptMinTrackSize.x = std::min(limits->ptMinTrackSize.x, limits->ptMaxSize.x);
                limits->ptMinTrackSize.y = std::min(limits->ptMinTrackSize.y, limits->ptMaxSize.y);
            }
            return 0;
        }
        case FitMaximizedMessage:
            FitMaximizedWindow();
            maximizedFitPending_ = false;
            return 0;
        case WM_NCHITTEST:
            return HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        case WM_NCLBUTTONDBLCLK:
            // The toolbar is a drag handle, but double-clicking it must not zoom.
            if (wParam == HTCAPTION) return 0;
            break;
        case WM_WINDOWPOSCHANGED: {
            const auto flags = reinterpret_cast<const WINDOWPOS*>(lParam)->flags;
            if ((flags & SWP_SHOWWINDOW) || !(flags & SWP_NOMOVE)) QueueMaximizedFit();
            if (flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW)) {
                const bool shown = IsWindowVisible(hwnd_) != FALSE;
                SyncWallpaperVisibility(shown && !IsIconic(hwnd_));
                SyncTodoVisibility(shown && !IsIconic(hwnd_));
                SyncIslandFeatures(shown && !IsIconic(hwnd_));
                if (layered_ && searchEdit_) searchSurface_.OnMessage(searchEdit_, WM_SHOWWINDOW, shown);
                // Windows may reuse a layered window's previous frame on show.
                if (shown) InvalidateRect(hwnd_, nullptr, FALSE);
                else ResetRenderTarget();
                if (shown) QueueIntroduction();
                PostMessageW(hwnd_, DockChangedMessage, 0, 0);
            }
            break;
        }
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) QueueIntroduction();
            if (wallpaperWindow_.Applying()) {
                UpdateSearchMetrics();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (activePage_) activePage_->Cancel(hwnd_);
            FinishPageTransition();
            SyncWallpaperVisibility(wParam != SIZE_MINIMIZED && IsWindowVisible(hwnd_));
            SyncTodoVisibility(wParam != SIZE_MINIMIZED && IsWindowVisible(hwnd_));
            SyncIslandFeatures(wParam != SIZE_MINIMIZED && IsWindowVisible(hwnd_));
            if (wParam == SIZE_MINIMIZED) {
                ResetRenderTarget();
                return 0;
            }
            if (activePage_ == &wallpaperPage_) wallpaperPage_.ViewportChanged();
            UpdateSearchMetrics();
            pageScroll_ = std::min(pageScroll_, MaxPageScroll());
            nameEditor_.Layout(Bounds(), searchFont_, searchLineHeight_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED: {
            RECT bounds = *reinterpret_cast<const RECT*>(lParam);
            MONITORINFO info{sizeof(info)};
            if (IsZoomed(hwnd_) && !IsIconic(hwnd_) &&
                GetMonitorInfoW(MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST), &info) && !IsRectEmpty(&info.rcWork))
                bounds = info.rcWork;
            SetWindowPos(hwnd_, nullptr, bounds.left, bounds.top,
                bounds.right - bounds.left, bounds.bottom - bounds.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            ResetRenderTarget();
            UpdateSearchMetrics();
            return 0;
        }
        case WM_ACTIVATE:
            active_ = LOWORD(wParam) != WA_INACTIVE;
            if (!active_ && activePage_) activePage_->Cancel(hwnd_);
            if (active_) startupDisabled_ = lume::platform::windows::RunEntryDisabledByUser(StartupName);
            PostMessageW(hwnd_, DockChangedMessage, 0, 0);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_SETTINGCHANGE:
            if (wParam == SPI_SETWORKAREA) QueueMaximizedFit();
            RefreshMotionPreference();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_COMMAND:
            if (nameEditor_.Handle() && HIWORD(wParam) == EN_SETFOCUS &&
                (reinterpret_cast<HWND>(lParam) == searchEdit_ || reinterpret_cast<HWND>(lParam) == wallpaperSearchEdit_))
                nameEditor_.Cancel();
            if (!lParam && LOWORD(wParam) == SettingsTray::OpenCommand) {
                OpenSettings();
                return 0;
            }
            if (!lParam && LOWORD(wParam) == SettingsTray::ExitCommand) {
                DestroyWindow(hwnd_);
                return 0;
            }
            if (wallpaperSearchEdit_ && reinterpret_cast<HWND>(lParam) == wallpaperSearchEdit_) {
                const auto event = HIWORD(wParam);
                if (event == EN_CHANGE) {
                    wchar_t query[WallpaperQueryLimit + 1]{};
                    GetWindowTextW(wallpaperSearchEdit_, query, static_cast<int>(std::size(query)));
                    if (wallpaperPage_.Query() != query) {
                        wallpaperPage_.SetQuery(query);
                        RefreshPage();
                    }
                } else if (event == EN_SETFOCUS || event == EN_KILLFOCUS) {
                    wallpaperPage_.SetSearchFocused(event == EN_SETFOCUS);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (reinterpret_cast<HWND>(lParam) == searchEdit_ && HIWORD(wParam) == EN_CHANGE) {
                wchar_t query[128]{};
                GetWindowTextW(searchEdit_, query, static_cast<int>(std::size(query)));
                searchText_ = query;
                sidebarScroll_ = 0.0f;
                navigation_.Filter(searchText_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (reinterpret_cast<HWND>(lParam) == searchEdit_ &&
                (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)) {
                searchFocused_ = HIWORD(wParam) == EN_SETFOCUS;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;
        case OpenPageMessage:
            SelectItem(wParam == 6 ? Page::Todos : wParam == 5 ? Page::DesktopWidgets : wParam == 4 ? Page::General : wParam == 3 && island_.Enabled() ? Page::IslandFeatures :
                wParam == 2 ? Page::Dock : Page::Island);
            OpenSettings();
            return 0;
        case OpenLocationMessage:
            SelectItem(Page::Location);
            OpenSettings();
            return 0;
        case OpenWidgetMessage:
            if (wParam <= static_cast<WPARAM>(Widget::Organizer)) {
                SelectItem(PageForWidget(static_cast<Widget>(wParam)));
                OpenSettings();
            }
            return 0;
        case WidgetChangedMessage:
            RefreshDesktopLevelWatcher();
            if (static_cast<Widget>(wParam) == Widget::TodayTodo) {
                islandTodos_.Changed();
                island_.RefreshTodos();
            }
            if(static_cast<Widget>(wParam)==Widget::Time) {
                desktopWidgets_.SetClockWeatherActive(timeWidget_.NeedsWeather());
                RefreshClockWeather();
            }
            if (static_cast<Widget>(wParam) == Widget::Weather) {
                RefreshClockWeather();
                if (!desktopWidgets_.WeatherCity().empty()) locationNotice_ = false;
                if (island_.NeedsWeather()) island_.SetWeather(desktopWidgets_.IslandWeather(),desktopWidgets_.IslandWeatherObservedAt());
                if (activePage_ == &islandWidgetsPage_ || navigation_.Current() == Page::General)
                    InvalidateRect(hwnd_, nullptr, FALSE);
            }
            if (activePage_ && (navigation_.Current() == Page::DesktopWidgets ||
                (todoPage_.Visible() && static_cast<Widget>(wParam) == Widget::TodayTodo) ||
                WidgetForPage(navigation_.Current()) == static_cast<Widget>(wParam))) {
                activePage_->Refresh(textRenderingLanguage_);
                RefreshPage();
            }
            return 0;
        case DockChangedMessage:
            dock_.Refresh();
            RefreshDesktopLevelWatcher();
            if (activePage_ == &dockPage_) {
                activePage_->Refresh(textRenderingLanguage_);
                RefreshPage();
            }
            return 0;
        case TaskbarChangedMessage:
            taskbar_.Refresh();
            if (activePage_ == &taskbarPage_) {
                activePage_->Refresh(textRenderingLanguage_);
                RefreshPage();
            }
            return 0;
        case DesktopIconsChangedMessage:
            if (activePage_ && activePage_ == desktopIconsPage_.get()) {
                activePage_->Refresh(textRenderingLanguage_);
                RefreshPage();
            }
            return 0;
        case WallpaperChangedMessage:
            wallpaperPlaylist_.DataChanged();
            wallpaper_.ReleaseIdle();
            if (activePage_ == &wallpaperSettingsPage_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
                wallpaperSettingsPage_.DataChanged();
                RefreshPage();
            }
            if ((activePage_ == &wallpaperPage_ || wallpaperPage_.Parked()) && IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
                wallpaperPage_.DataChanged();
                if (activePage_==&wallpaperPage_) RefreshPage();
            }
            return 0;
        case WallpaperImageMessage:
            if ((activePage_ == &wallpaperPage_ || activePage_ == &wallpaperSettingsPage_) &&
                IsWindowVisible(hwnd_) && !IsIconic(hwnd_))
                InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_DISPLAYCHANGE:
        case IslandChangedMessage:
            desktopWidgets_.SetIslandWeatherActive(island_.NeedsWeather());
            if (message == WM_DISPLAYCHANGE) {
                QueueMaximizedFit();
                PostMessageW(hwnd_, DockChangedMessage, 0, 0);
            }
            if (message == WM_DISPLAYCHANGE || !island_.Enabled()) island_.RefreshScreens();
            if (!island_.Enabled()) {
                const auto previous = navigation_.Current();
                navigation_.RemoveChild(Page::IslandWidgets);
                navigation_.RemoveChild(Page::IslandFeatures);
                if (previous != navigation_.Current()) ShowPage(-1);
            }
            if (Section(navigation_.Current()) == Page::Island && activePage_) {
                if (!island_.Enabled()) activePage_->Cancel(hwnd_);
                activePage_->Refresh(textRenderingLanguage_);
                RefreshPage();
            }
            return 0;
        case ApplicationSettingsMessage:
            RefreshApplicationSettings();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_CTLCOLOREDIT:
            if (reinterpret_cast<HWND>(lParam) == searchEdit_ ||
                (nameEditor_.Handle() && reinterpret_cast<HWND>(lParam) == nameEditor_.Handle()) ||
                (wallpaperSearchEdit_ && reinterpret_cast<HWND>(lParam) == wallpaperSearchEdit_)) {
                const bool sidebar = reinterpret_cast<HWND>(lParam) == searchEdit_;
                SetTextColor(reinterpret_cast<HDC>(wParam), RGB(36, 36, 40));
                SetBkColor(reinterpret_cast<HDC>(wParam), sidebar ? RGB(226, 225, 228) : RGB(255, 255, 255));
                SetBkMode(reinterpret_cast<HDC>(wParam), OPAQUE);
                return sidebar ? reinterpret_cast<LRESULT>(searchBrush_) :
                    reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
            }
            break;
        case WM_MOUSEWHEEL:
            if (tour_.Active()) return 0;
            if (nameEditor_.Handle() || (activePage_ && activePage_->Dragging())) return 0;
            FinishPageTransition();
            ScrollAtCursor(GET_WHEEL_DELTA_WPARAM(wParam), {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        case WM_CANCELMODE:
        case WM_CAPTURECHANGED:
            if (activePage_ && activePage_->Dragging()) {
                activePage_->Cancel(hwnd_);
                RefreshPage();
            }
            break;
        case WM_MOUSELEAVE:
            if (tour_.Active() && tour_.Hover(-1,-1)) InvalidateRect(hwnd_,nullptr,FALSE);
            SetHover(windowButtonHover_, false);
            if (activePage_ == &todoPage_ && todoPage_.Hover(Bounds(), -1, -1))
                InvalidateRect(hwnd_, nullptr, FALSE);
            if (activePage_ == &wallpaperPage_ && wallpaperPage_.Hover(Bounds(), -1, -1))
                InvalidateRect(hwnd_, nullptr, FALSE);
            if (activePage_ == &wallpaperSettingsPage_ && wallpaperSettingsPage_.Hover(Bounds(), -1, -1))
                InvalidateRect(hwnd_, nullptr, FALSE);
            break;
        case WM_MOUSEMOVE:
            if (tour_.Active() && !(activePage_ && activePage_->Dragging())) {
                if (tour_.Hover(GET_X_LPARAM(lParam)*96.f/Dpi(),GET_Y_LPARAM(lParam)*96.f/Dpi())) {
                    TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd_,0};
                    TrackMouseEvent(&track);
                    InvalidateRect(hwnd_,nullptr,FALSE);
                }
                return 0;
            }
            SetHover(windowButtonHover_, GET_X_LPARAM(lParam) >= DipToPixelInt(16, Dpi()) &&
                GET_X_LPARAM(lParam) <= DipToPixelInt(84, Dpi()) &&
                GET_Y_LPARAM(lParam) >= DipToPixelInt(14, Dpi()) && GET_Y_LPARAM(lParam) <= DipToPixelInt(34, Dpi()));
            if (activePage_ == &wallpaperSettingsPage_ && !activePage_->Dragging()) {
                const float unit = 96.f / Dpi();
                if (wallpaperSettingsPage_.Hover(Bounds(), GET_X_LPARAM(lParam) * unit, GET_Y_LPARAM(lParam) * unit)) {
                    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
                    TrackMouseEvent(&track);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (activePage_ == &todoPage_) {
                const float unit = 96.f / Dpi();
                if (todoPage_.Hover(Bounds(), GET_X_LPARAM(lParam) * unit, GET_Y_LPARAM(lParam) * unit)) {
                    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
                    TrackMouseEvent(&track);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (activePage_ == &wallpaperPage_) {
                const float unit = 96.f / Dpi();
                if (wallpaperPage_.Hover(Bounds(), GET_X_LPARAM(lParam) * unit - SidebarDip(), GET_Y_LPARAM(lParam) * unit)) {
                    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
                    TrackMouseEvent(&track);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            [[fallthrough]];
        case WM_LBUTTONUP:
            if (activePage_ && activePage_->Dragging()) {
                const float factor = 96.f / Dpi();
                activePage_->Drag(hwnd_, Bounds(), GET_X_LPARAM(lParam) * factor,
                    GET_Y_LPARAM(lParam) * factor, message == WM_LBUTTONUP);
                RefreshPage();
                return 0;
            }
            break;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT point{};
                GetCursorPos(&point);
                ScreenToClient(hwnd_, &point);
                const float factor = 96.0f / Dpi();
                if (tour_.Active()) {
                    const float x=point.x*factor, y=point.y*factor;
                    const bool hand = tour_.Hit(x,y)!=Tour::Action::None || (x<SidebarDip() &&
                        SidebarItemAt(y).has_value());
                    SetCursor(LoadCursorW(nullptr,hand ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
                if (HitLocationNotice(point.x * factor, point.y * factor)) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
                if (HitWallpaperSearch(point.x * factor, point.y * factor)) {
                    SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
                    return TRUE;
                }
                const float pageX = point.x * factor - (activePage_ == &wallpaperPage_ ? SidebarDip() : 0.f);
                if ((activePage_ && activePage_->Hit(Bounds(), pageX, point.y * factor)) ||
                    ContentRowAt(point.x * factor, point.y * factor) >= 0) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        case WM_LBUTTONDOWN:
            OnClick(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_LBUTTONDBLCLK:
            return 0;
        case WM_SYSKEYDOWN:
            if (activePage_ == &dockPage_ && dockPage_.Capturing()) {
                HandleContentKey(wParam);
                return 0;
            }
            break;
        case WM_KILLFOCUS:
            if (activePage_ == &wallpaperSettingsPage_) {
                wallpaperSettingsPage_.CommitInterval();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        case WM_KEYDOWN:
            if (tour_.Active()) {
                if (!(lParam & (1 << 30))) TourAction(tour_.Key(wParam,GetKeyState(VK_SHIFT)<0));
                return 0;
            }
            if (locationNotice_ && (wParam == VK_ESCAPE || wParam == VK_RETURN)) {
                locationNotice_ = false;
                if (wParam == VK_RETURN) SelectItem(Page::Location);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (activePage_ == &dockPage_ && dockPage_.Capturing()) {
                HandleContentKey(wParam);
                return 0;
            }
            if (SearchShortcut(wParam)) {
                FocusSearch();
                return 0;
            }
            if (!(lParam & (1 << 30)) && HandleContentKey(wParam)) return 0;
            if (wParam == VK_ESCAPE && !searchText_.empty()) {
                SetWindowTextW(searchEdit_, L"");
                SetFocus(searchEdit_);
                return 0;
            }
            break;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd_, &paint);
            if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) Paint();
            EndPaint(hwnd_, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            probe_.Tick(hwnd_, true);
            wallpaperPlaylist_.Shutdown();
            nameEditor_.Cancel();
            todoPage_.Hide();
            animationClock_.Pause();
            animationTimerRunning_ = false;
            ReleaseWallpaperSearch();
            if (activePage_) activePage_->Leave(hwnd_);
            if (applicationSettings_) {
                applicationSettings_->Shutdown();
                applicationSettings_->FlushPreferences();
            }
            dock_.Shutdown();
            lume::platform::windows::control_center::StatusStrip::SetMenu(nullptr);
            lume::remake::CancelContextMenus();
            lume::remake::UninstallWidgetPopover();
            island_.Shutdown();
            islandTodos_.Detach();
            desktopWidgets_.Shutdown();
            timeWidget_.Shutdown();
            if (desktopLevelWatcherStarted_) {
                desktopLevelWatcher_.Stop();
                desktopLevelWatcherStarted_ = false;
            }
            taskbar_.Shutdown();
            wallpaper_.Shutdown();
            tray_.Remove(hwnd_);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd_, message, wParam, lParam);
    }

    bool Initialize() {
        RefreshMotionPreference();
        InitializeApplicationSettings();
        if (!ui_.Initialize(textRenderingLanguage_)) return false;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wicFactory_.GetAddressOf())))) return false;

        searchBrush_ = CreateSolidBrush(RGB(226, 225, 228));
        searchEdit_ = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_NOHIDESEL,
            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(1), instance_, nullptr);
        if (!searchEdit_ || !searchBrush_) return false;
        SetWindowSubclass(searchEdit_, SearchSubclass, 1, reinterpret_cast<DWORD_PTR>(this));
        UpdateSearchLanguage();
        UpdateSearchMetrics();

        materialSettings_.Initialize(RemakeSettingsPreferencesPath(L"materials.json"));
        menuStyleSettings_.Initialize(lume::platform::windows::GetMenuStylePreferencesPath());
        InitializeDesktopAppearance();
        InitializeDesktopIcons();
        InitializeWidgets();
        const bool restored = upgradeProfile.CanRestore(L"dynamic-island.json") &&
            upgradeProfile.CanRestore(L"dynamic-island-display.json") &&
            island_.Initialize(instance_, RemakeSettingsPreferencesPath(L"dynamic-island.json"),
            [window = hwnd_] { PostMessageW(window, IslandChangedMessage, 0, 0); },
            [window = hwnd_] { PostMessageW(window, OpenPageMessage, 0, 0); }, textRenderingLanguage_ == "en",
            [window = hwnd_] { PostMessageW(window, OpenPageMessage, 1, 0); },
            [window = hwnd_] { PostMessageW(window, OpenPageMessage, 3, 0); },
            islandTodos_.Source([window = hwnd_] { PostMessageW(window, OpenPageMessage, 6, 0); }));
        islandPage_.SetError(!restored);
        island_.WatchMusic(hwnd_, IslandMediaMessage);
        island_.SetWeatherRequestHandler([this] { RequestLocation(); });
        island_.SetOpenWeatherSettingsHandler([window = hwnd_] { PostMessageW(window, OpenLocationMessage, 0, 0); });
        desktopWidgets_.SetIslandWeatherActive(island_.NeedsWeather());
        if (island_.NeedsWeather()) island_.SetWeather(desktopWidgets_.IslandWeather(),desktopWidgets_.IslandWeatherObservedAt());
        const auto wallpaperRoot = userStorage.Directory(true).u8string();
        // No legacy profile is a normal fresh/portable install, not an unreadable
        // one. Marking settingsUnavailable here makes Find() return nullopt, which
        // the wallpaper actor reports as WALLPAPER_LEGACY_STORAGE_UNAVAILABLE.
        const lume::remake::LegacyWallpaperPaths legacyWallpapers{
            std::filesystem::u8path(legacyRoots.settings), ExecutableDirectory(),
            std::filesystem::u8path(legacyRoots.localData), false,
            privateSettings / L"Wallpapers" / L"frames", std::filesystem::u8path(legacyRoots.previousProgram)};
        if (!wallpaperRoot.empty()) wallpaperPage_.SetCacheDirectory(wallpaperRoot + "/covers");
        wallpaper_.Initialize(instance_, hwnd_, wallpaperRoot,
            [window = hwnd_] { PostMessageW(window, WallpaperChangedMessage, 0, 0); },
            applicationSettingsPreferences_.performanceSettings, legacyWallpapers);
        wallpaperPlaylist_.Initialize(hwnd_, wallpaperRoot);
        wallpaperSettingsPage_.Configure(hwnd_, WallpaperImageMessage, wallpaperRoot.empty() ? "" : wallpaperRoot + "/covers");
        // Restore can apply the saved policy from the settings worker.
        // The wallpaper controller must already own the correct profile.
        if (applicationSettings_) applicationSettings_->Restore();
        return true;
    }

    void InitializeDesktopAppearance() {
        using StatusStrip = lume::platform::windows::control_center::StatusStrip;
        StatusStrip::SetMenu(
            [](HWND owner, POINT at, const std::vector<IceWidgetMenu::Entry>& entries, StatusStrip::MenuKind kind) {
                using Appearance = lume::remake::ContextMenuAppearance;
                return lume::remake::TrackContextMenu(owner, at, entries,
                    lume::platform::windows::dock_ui::Language(), nullptr, true, false,
                    kind == StatusStrip::MenuKind::Start ? Appearance::StartMenu : Appearance::DesktopStatus);
            });
        lume::platform::windows::TaskbarPaths paths;
        paths.stateFile = RemakeSettingsPreferencesPath(L"taskbar.json");
        paths.payloadRoot = ExecutableDirectory() / L"taskbar-runtime";
        paths.cacheRoot = privateSettings / L"native-taskbar-runtime";
        paths.allowSystemEffects = true;
        if (upgradeProfile.CanRestore(L"taskbar.json"))
            taskbar_.Initialize(instance_, paths,
                [window = hwnd_] { PostMessageW(window, TaskbarChangedMessage, 0, 0); });
        lume::remake::DockControllerOptions dockOptions;
        // Desktop widget bands and Dock share one Explorer watcher owned here.
        dockOptions.watchDesktop = false;
        dockOptions.openSectionSettings = [this](lume::shell::DockSettingsSection section, HWND owner, POINT anchor) {
            lume::remake::ShowDockQuickEditor(owner, anchor, section, dock_, materialSettings_, textRenderingLanguage_, &ui_);
        };
        dockOptions.remapOrganizer = [this](const auto& from, const auto& to) {
            return desktopWidgets_.RemapItemPaths(from, to);
        };
        const bool restored = upgradeProfile.CanRestore(L"dock.json") &&
            dock_.Initialize(instance_, RemakeSettingsPreferencesPath(L"dock.json"),
            [window = hwnd_] { PostMessageW(window, DockChangedMessage, 0, 0); },
            [window = hwnd_] { PostMessageW(window, SettingsTray::Open, 0, 0); },
            [window = hwnd_] { PostMessageW(window, OpenPageMessage, 2, 0); },
            // Minimized settings still belong in Running apps. Only closing to the tray hides the window.
            [window = hwnd_] { return IsWindowVisible(window) != FALSE; },
            [window = hwnd_] { return window; }, textRenderingLanguage_ == "en", std::move(dockOptions));
        dock_.SetLanguage(textRenderingLanguage_);
        dock_.SetNotificationAreaReveal([this] { taskbar_.RevealForTray(); });
        dockPage_.SetError(!restored);
        RefreshDesktopLevelWatcher();
    }

    void InitializeDesktopIcons() {
        const auto path = RemakeSettingsPreferencesPath(L"desktop-icons.json");
        if (path.empty()) return;
        desktopIcons_ = std::make_unique<lume::shell::DesktopIconsSession>(
            instance_, path,
            [this](const std::wstring&, bool) {
                if (hwnd_) PostMessageW(hwnd_, DesktopIconsChangedMessage, 0, 0);
            });
        desktopIconsPage_ = std::make_unique<lume::remake::DesktopIconsPage>(*desktopIcons_);
        // A fresh profile stays inactive: the session's global input hook is only
        // installed once the user enables icon hiding on the restored page. This
        // keeps the fullscreen-game cursor path untouched by default.
        const bool restored = upgradeProfile.CanRestore(L"desktop-icons.json") &&
            desktopIcons_->Restore(false);
        desktopIconsPage_->SetError(!restored);
    }

    void InitializeWidgets() {
        lume::remake::InstallWidgetPopover(textRenderingLanguage_, &ui_);
        lume::platform::windows::TodoSheetWindow::SetLanguage(textRenderingLanguage_);
        lume::remake::DesktopWidgetOptions options;
        options.instance = instance_;
        options.owner = hwnd_;
        options.musicChangedMessage = WidgetMediaMessage;
        options.openOrganizerIconSettings = [this](HWND owner, POINT anchor) {
            lume::remake::ShowOrganizerIconEditor(owner, anchor, desktopWidgets_, textRenderingLanguage_, &ui_);
        };
        options.directory = RemakeSettingsPreferencesPath(L"Widgets");
        options.legacyDirectory = legacyRoots.settings;
        // Same as the wallpaper paths above: an absent legacy profile means
        // "nothing to import", not "the old location could not be checked".
        options.legacyUnavailable = false;
        options.materials = &materialSettings_;
        options.locationHint = Tr(labels::LocationHint);
        options.openLocation = [window = hwnd_] { PostMessageW(window, OpenLocationMessage, 0, 0); };
        options.requestLocation = [this] { RequestLocation(); };
        options.changed = [window = hwnd_](Widget kind) {
            PostMessageW(window, WidgetChangedMessage, static_cast<WPARAM>(kind), 0);
        };
        options.openSettings = [window = hwnd_](Widget kind) {
            PostMessageW(window, OpenWidgetMessage, static_cast<WPARAM>(kind), 0);
        };
        options.remapDock = [this](const auto& from, const auto& to) { return dock_.RemapItemPaths(from, to); };
        options.addToDock = [this](const std::string& path, bool launchpad) { return dock_.AddPath(path, launchpad); };
        desktopWidgetCatalogPage_.SetError(!desktopWidgets_.Initialize(std::move(options)));
        const bool restored = timeWidget_.Initialize(instance_,
            RemakeSettingsPreferencesPath(L"desktop-clock.json"),
            [this] { return hwnd_; },
            [window = hwnd_] { PostMessageW(window, WidgetChangedMessage, static_cast<WPARAM>(Widget::Time), 0); },
            [this] {
                SelectItem(Page::DesktopWidgetTime);
                OpenSettings();
            },
            [this](uint32_t scope) {
                return materialSettings_.SaveCornerRadius(scope, std::nullopt);
            });
        timeWidgetPage_.SetError(!restored);
        RefreshDesktopLevelWatcher();
    }

    void RefreshDesktopLevelWatcher() {
        const bool needed = dock_.Running() || timeWidget_.Running() || desktopWidgets_.Running();
        if (needed && !desktopLevelWatcherStarted_) {
            desktopLevelWatcherStarted_ = desktopLevelWatcher_.Start(instance_);
        } else if (!needed && desktopLevelWatcherStarted_) {
            desktopLevelWatcher_.Stop();
            desktopLevelWatcherStarted_ = false;
        }
    }

    void InitializeApplicationSettings() {
        try {
            if (!upgradeProfile.CanRestore(L"application-settings.json"))
                throw std::runtime_error("settings-upgrade");
            lume::shell::ApplicationSettingsOptions options;
            options.preferencesPath = RemakeSettingsPreferencesPath(L"application-settings.json");
            if (options.preferencesPath.empty()) throw std::runtime_error("settings-path");
            options.startupValueName = StartupName;
            options.startupProductName = StartupName;
            applicationSettings_ = std::make_unique<lume::shell::ApplicationSettingsSession>(
                instance_, std::move(options),
                [this](const std::wstring&) {
                    if (hwnd_) PostMessageW(hwnd_, ApplicationSettingsMessage, 0, 0);
                },
                [this](const lume::application_settings::Preferences::PerformanceSettings& settings) {
                    return wallpaper_.SetPerformanceSettings(settings);
                });
            RefreshApplicationSettings();
        } catch (...) {
            applicationSettings_.reset();
            applicationSettingsError_ = "settings-internal";
            performancePage_.SetStatus(true, labels::SettingsUnavailable);
        }
    }

    void RefreshApplicationSettings() {
        if (!applicationSettings_) return;
        const std::string previousLanguage = textRenderingLanguage_;
        applicationSettingsState_ = applicationSettings_->State();
        applicationSettingsPreferences_ = applicationSettings_->Preferences();
        applicationSettingsBusy_ = applicationSettings_->HasWork();
        startupDisabled_ = lume::platform::windows::RunEntryDisabledByUser(StartupName);
        textRenderingLanguage_ = applicationSettingsPreferences_.language;
        if (textRenderingLanguage_.empty()) textRenderingLanguage_ = "zh-CN";
        if (previousLanguage != textRenderingLanguage_) RefreshTextRendering();
        try {
            const std::string json = lume::text::Utf8(applicationSettingsState_);
            applicationSettingsError_ = lume::application_settings::detail::ParseObject(json)
                .value("error", std::string{});
        } catch (...) {
            applicationSettingsError_ = "settings-internal";
        }
        auto error = labels::Empty;
        if (applicationSettingsError_ == "performance-rollback") error = labels::PerformanceRollback;
        else if (applicationSettingsError_.rfind("performance-", 0) == 0) error = labels::PerformanceFailed;
        else if (savingPerformance_ && !applicationSettingsBusy_ && !applicationSettingsError_.empty())
            error = labels::SettingsSaveFailed;
        performancePage_.SetStatus(applicationSettingsBusy_, error);
        if (!applicationSettingsBusy_) {
            savingPerformance_ = false;
            if (activePage_ == &performancePage_) performancePage_.Refresh(textRenderingLanguage_);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    const wchar_t* Tr(const labels::Text& text) const {
        return text.For(textRenderingLanguage_);
    }

    void UpdateSearchLanguage() {
        if (!searchEdit_) return;
        SendMessageW(searchEdit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(Tr(labels::Search)));
        if (wallpaperSearchEdit_)
            SendMessageW(wallpaperSearchEdit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(Tr(labels::wall::Search)));
        InvalidateRect(searchEdit_, nullptr, TRUE);
        navigation_.Filter(searchText_);
    }

    void RefreshTextRendering() {
        desktopWidgets_.SetWeatherHint(Tr(labels::LocationHint));
        lume::remake::CancelContextMenus();
        ui_.SetLanguage(textRenderingLanguage_);
        lume::remake::InstallWidgetPopover(textRenderingLanguage_, &ui_);
        island_.SetEnglish(textRenderingLanguage_ == "en");
        lume::platform::windows::TodoSheetWindow::SetLanguage(textRenderingLanguage_);
        dock_.SetLanguage(textRenderingLanguage_);
        if (activePage_) activePage_->Refresh(textRenderingLanguage_);
        UpdateSearchLanguage();
        UpdateSearchMetrics();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    UINT Dpi() const {
        return hwnd_ ? GetDpiForWindow(hwnd_) : GetDpiForSystem();
    }

    static float SidebarWidthFor(float width) {
        return std::min(SidebarWidth, std::max(220.0f, width * 0.31f));
    }

    float SidebarDip() const {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const float width = static_cast<float>(client.right - client.left) * 96.0f / static_cast<float>(Dpi());
        return SidebarWidthFor(width);
    }

    HFONT CreateSearchFont(UINT dpi) const {
        LOGFONTW font{};
        font.lfWeight = static_cast<LONG>(ui_.body->GetFontWeight());
        font.lfCharSet = DEFAULT_CHARSET;
        font.lfOutPrecision = OUT_DEFAULT_PRECIS;
        font.lfClipPrecision = CLIP_DEFAULT_PRECIS;
        font.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
        lstrcpynW(font.lfFaceName, ui_.Family(), LF_FACESIZE);

        // EDIT does not use DirectWrite's CJK fallback. Resolve the same
        // installed family here so search does not fall back to a serif face.
        ComPtr<IDWriteFactory> factory;
        ComPtr<IDWriteFontCollection> collection;
        ComPtr<IDWriteGdiInterop> interop;
        if (textRenderingLanguage_ != "en" &&
            SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(factory.GetAddressOf()))) &&
            SUCCEEDED(factory->GetSystemFontCollection(&collection)) &&
            SUCCEEDED(factory->GetGdiInterop(&interop))) {
            const bool traditional = textRenderingLanguage_ == "zh-TW";
            const wchar_t* candidates[] = {
                traditional ? L"PingFang TC" : L"PingFang SC",
                traditional ? L"Noto Sans TC" : L"Noto Sans SC",
                traditional ? L"Microsoft JhengHei UI" : L"Microsoft YaHei UI",
            };
            for (const wchar_t* candidate : candidates) {
                UINT32 index = 0;
                BOOL exists = FALSE;
                ComPtr<IDWriteFontFamily> family;
                ComPtr<IDWriteFont> match;
                BOOL systemFont = FALSE;
                if (SUCCEEDED(collection->FindFamilyName(candidate, &index, &exists)) && exists &&
                    SUCCEEDED(collection->GetFontFamily(index, &family)) &&
                    SUCCEEDED(family->GetFirstMatchingFont(ui_.body->GetFontWeight(),
                        DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &match)) &&
                    SUCCEEDED(interop->ConvertFontToLOGFONT(match.Get(), &font, &systemFont))) break;
            }
        }
        font.lfHeight = -static_cast<LONG>(std::lround(ui_.body->GetFontSize() * dpi / 96.f));
        // The layered Direct2D frame also uses grayscale antialiasing.
        font.lfQuality = ANTIALIASED_QUALITY;
        return CreateFontIndirectW(&font);
    }

    void UpdateSearchMetrics() {
        if (!searchEdit_) return;
        const UINT currentDpi = Dpi();
        if (!searchFont_ || searchFontDpi_ != currentDpi || searchFontLanguage_ != textRenderingLanguage_) {
            const HFONT replacement = CreateSearchFont(currentDpi);
            if (replacement) {
                const HFONT previous = searchFont_;
                searchFont_ = replacement;
                searchFontDpi_ = currentDpi;
                searchFontLanguage_ = textRenderingLanguage_;
                SendMessageW(searchEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(searchFont_), FALSE);
                if (wallpaperSearchEdit_)
                    SendMessageW(wallpaperSearchEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(searchFont_), FALSE);
                if (previous) DeleteObject(previous);
            }
        }
        TEXTMETRICW metrics{};
        const HDC dc = GetDC(searchEdit_);
        if (dc) {
            const HGDIOBJ previous = SelectObject(dc, searchFont_);
            GetTextMetricsW(dc, &metrics);
            if (previous) SelectObject(dc, previous);
            ReleaseDC(searchEdit_, dc);
        }
        const int dpi = static_cast<int>(Dpi());
        const float side = SidebarDip();
        const int left = DipToPixelInt(36.0f, dpi);
        const int fieldTop = DipToPixelInt(SearchTop - 1.f, dpi);
        const int fieldBottom = DipToPixelInt(SearchTop + SearchHeight, dpi);
        searchLineHeight_ = metrics.tmHeight > 0 ? metrics.tmHeight : DipToPixelInt(17.f, dpi);
        const int top = fieldTop + (fieldBottom - fieldTop - searchLineHeight_) / 2;
        const int right = DipToPixelInt(side - 18.0f, dpi);
        SetWindowPos(searchEdit_, nullptr, left, top, std::max(0, right - left), searchLineHeight_,
            SWP_NOZORDER | SWP_NOACTIVATE);
        PositionWallpaperSearch();
        InvalidateRect(searchEdit_, nullptr, TRUE);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    // The page paints the rounded field and icon. The EDIT owns just the
    // text area, in client pixels, and stays pinned while the grid scrolls.
    void PositionWallpaperSearch() {
        if (!wallpaperSearchEdit_) return;
        const auto field = wallpaperPage_.SearchRect(Bounds());
        const auto side = SidebarDip();
        const UINT dpi = Dpi();
        const int left = DipToPixelInt(side + field.left + 30.f, dpi);
        const int right = DipToPixelInt(side + field.right - 10.f, dpi);
        const int top = DipToPixelInt(field.top, dpi);
        const int height = DipToPixelInt(field.bottom, dpi) - top;
        const int line = std::max(0, std::min(height, searchLineHeight_));
        const int y = top + (height - line) / 2;
        const RECT bounds{left, y, std::max(left, right), y + line};
        if (!EqualRect(&bounds, &wallpaperSearchBounds_) &&
            SetWindowPos(wallpaperSearchEdit_, nullptr, left, y, bounds.right - left, line,
                SWP_NOZORDER | SWP_NOACTIVATE | (tour_.Active() && !(TourSearch() && GetFocus()==wallpaperSearchEdit_) ? SWP_HIDEWINDOW : SWP_SHOWWINDOW)))
            wallpaperSearchBounds_ = bounds;
    }

    void SyncWallpaperQuery() {
        if (!wallpaperSearchEdit_) return;
        PositionWallpaperSearch();
        if (wallpaperSearchSurface_.Composing()) return;
        // Each tab owns its query. Restore it on a switch or after import
        // without resetting the caret on ordinary progress notifications.
        wchar_t current[WallpaperQueryLimit + 1]{};
        GetWindowTextW(wallpaperSearchEdit_, current, static_cast<int>(std::size(current)));
        if (wallpaperPage_.Query() != current)
            SetWindowTextW(wallpaperSearchEdit_, wallpaperPage_.Query().c_str());
    }

    bool HitWallpaperSearch(float x, float y) const {
        if (!wallpaperSearchEdit_) return false;
        const auto field = wallpaperPage_.SearchRect(Bounds());
        x -= SidebarDip();
        return x >= field.left && x < field.right && y >= field.top && y < field.bottom;
    }

    void ReleaseWallpaperSearch() {
        if (!wallpaperSearchEdit_) return;
        if (GetFocus() == wallpaperSearchEdit_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_))
            SetFocus(hwnd_);
        DestroyWindow(wallpaperSearchEdit_);
        wallpaperSearchEdit_ = nullptr;
        wallpaperSearchBounds_ = {};
        wallpaperPage_.SetSearchFocused(false);
    }

    void CreateWallpaperSearch() {
        if (wallpaperSearchEdit_) return;
        wallpaperSearchEdit_ = CreateWindowExW(0, L"EDIT", wallpaperPage_.Query().c_str(),
            WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd_,
            reinterpret_cast<HMENU>(WallpaperSearchId), instance_, nullptr);
        if (!wallpaperSearchEdit_) return;
        if (!SetWindowSubclass(wallpaperSearchEdit_, SearchSubclass, WallpaperSearchId, reinterpret_cast<DWORD_PTR>(this))) {
            ReleaseWallpaperSearch();
            return;
        }
        SendMessageW(wallpaperSearchEdit_, EM_SETLIMITTEXT, WallpaperQueryLimit, 0);
        SendMessageW(wallpaperSearchEdit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(Tr(labels::wall::Search)));
        SendMessageW(wallpaperSearchEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(searchFont_), FALSE);
        PositionWallpaperSearch();
    }

    static bool SearchShortcut(WPARAM key) {
        return key == 'F' && (GetKeyState(VK_CONTROL) & 0x8000) &&
            !(GetKeyState(VK_MENU) & 0x8000) && !(GetKeyState(VK_SHIFT) & 0x8000);
    }

    void FocusSearch() {
        const HWND edit = wallpaperSearchEdit_ ? wallpaperSearchEdit_ : searchEdit_;
        SetFocus(edit);
        SendMessageW(edit, EM_SETSEL, 0, -1);
    }

    void DrawSearchIcon(float left, float top) {
        const Palette palette;
        ui_.SetBrush(palette.secondary);
        ui_.target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(left + 5.5f, top + 5.5f), 4.4f, 4.4f),
            ui_.brush.Get(), 1.4f);
        ui_.target->DrawLine(D2D1::Point2F(left + 9.0f, top + 9.0f),
            D2D1::Point2F(left + 13.0f, top + 13.0f), ui_.brush.Get(), 1.4f);
    }

    void SetHover(MotionValue& motion, bool hover) {
        const float target = hover ? 1.f : 0.f;
        if (motion.Target() == target) return;
        if (hover) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
        }
        motion.Retarget(target, MotionValue::Clock::now(), MotionValue::Duration(animationsEnabled_ ? 90 : 0));
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void PaintWindowButtons() {
        constexpr float centerY = 24.0f;
        constexpr float radius = 7.0f;
        ui_.FillEllipse(26.0f, centerY, radius, radius, D2D1::ColorF(0xFF5F57));
        ui_.FillEllipse(50.0f, centerY, radius, radius, D2D1::ColorF(0xFEBC2E));
        ui_.FillEllipse(74.0f, centerY, radius, radius, D2D1::ColorF(0x28C840));
        const float amount = windowButtonHover_.Value(frameTime_);
        if (amount <= 0.f) return;
        const auto stroke = [this, amount](float left, float top, float right, float bottom, UINT32 color) {
            ui_.SetBrush(D2D1::ColorF(color, .84f * amount));
            ui_.target->DrawLine(D2D1::Point2F(left, top), D2D1::Point2F(right, bottom), ui_.brush.Get(), 1.4f);
        };
        stroke(23.2f, 21.2f, 28.8f, 26.8f, 0x68110c);
        stroke(23.2f, 26.8f, 28.8f, 21.2f, 0x68110c);
        stroke(46.3f, centerY, 53.7f, centerY, 0x664000);
        stroke(70.3f, centerY, 77.7f, centerY, 0x054b0a);
        stroke(74.f, 20.3f, 74.f, 27.7f, 0x054b0a);
    }

    D2D1_COLOR_F NavigationTextColor(float top, float height, D2D1_COLOR_F normal,
        D2D1_COLOR_F highlighted) const {
        if (!active_) return normal;
        const float selectionTop = navigationTop_.Value(frameTime_);
        const float overlap = std::max(0.f, std::min(top + height,
            selectionTop + navigationHeight_.Value(frameTime_)) - std::max(top, selectionTop));
        const float amount = std::clamp(overlap / height, 0.f, 1.f) * navigationOpacity_.Value(frameTime_);
        return D2D1::ColorF(normal.r + (highlighted.r - normal.r) * amount,
            normal.g + (highlighted.g - normal.g) * amount,
            normal.b + (highlighted.b - normal.b) * amount,
            normal.a + (highlighted.a - normal.a) * amount);
    }

    float NavigationStart() const {
        return SearchTop + SearchHeight + 14.f;
    }

    float NavigationGap(float height) const {
        if (!searchText_.empty()) return 0.f;
        const float room=height-NavigationStart()-8.f-25.f*navigation_.Visible().size();
        return std::clamp(room/3.f,0.f,11.f);
    }

    float NavigationRowHeight(float height) const {
        const auto count = static_cast<float>(navigation_.Visible().size());
        if (count == 0) return SidebarRowHeight;
        return std::clamp((height - NavigationStart() - 8.f - 3*NavigationGap(height)) / count,
            25.f, SidebarRowHeight);
    }

    float NavigationRowTop(std::size_t index, float height) const {
        int breaks = 0;
        if (searchText_.empty()) {
            for (std::size_t row = 0; row <= index && row < navigation_.Visible().size(); ++row) {
                const auto page = navigation_.Visible()[row]->page;
                if (page == Page::Wallpaper || page == Page::Todos || page == Page::Guide) ++breaks;
            }
        }
        return NavigationStart() + index*NavigationRowHeight(height) + breaks*NavigationGap(height) - sidebarScroll_;
    }

    std::optional<Page> SidebarItemAt(float y) const {
        const float height = PageHeight();
        if (y < NavigationStart() || y >= height - 6.f) return {};
        for (std::size_t i=0;i<navigation_.Visible().size();++i) {
            const float top=NavigationRowTop(i,height);
            const auto page = navigation_.Visible()[i]->page;
            if (y>=top && y<top+NavigationRowHeight(height)) return page;
        }
        return {};
    }

    void PaintNavigation(float height, float sidebar) {
        const Palette palette;
        const float rowHeight = NavigationRowHeight(height);
        const float clipTop = SearchTop + SearchHeight + 6.0f;
        const float clipBottom = height - 6.0f;
        ui_.target->PushAxisAlignedClip(D2D1::RectF(0.0f, clipTop, sidebar, clipBottom),
            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        std::size_t index = 0;
        for (const auto* item : navigation_.Visible()) {
            const float y=NavigationRowTop(index++,height);
            const float left = 10.0f;
            const float right = sidebar - 10.0f;
            const float bottom = y + rowHeight;
            if (bottom >= clipTop && y <= clipBottom) {
                const float iconLeft = left + 8.0f;
                const float iconTop = y + (rowHeight - 20.0f) / 2.0f;
                ui_.FillRoundRect(iconLeft, iconTop, iconLeft + 20, iconTop + 20, 5,
                    D2D1::ColorF(item->color));
                if (item->page == Page::Guide) {
                    const auto center = D2D1::Point2F(iconLeft+10,iconTop+10);
                    ui_.SetBrush(palette.white);
                    ui_.target->DrawEllipse(D2D1::Ellipse(center,6.8f,6.8f),ui_.brush.Get(),1.25f);
                    const auto line = [&](float a,float b,float u,float v) {
                        ui_.target->DrawLine({center.x+a,center.y+b},{center.x+u,center.y+v},ui_.brush.Get(),1.3f);
                    };
                    line(-3,3,-1,-1); line(-1,-1,3,-3);
                    line(3,-3,1,1); line(1,1,-3,3);
                } else if (item->page == Page::Wallpaper) {
                    ui_.DrawRoundRect(iconLeft + 3.5f, iconTop + 4.5f, iconLeft + 16.5f, iconTop + 15.5f, 2.f, palette.white, 1.2f);
                    ui_.FillEllipse(iconLeft + 7, iconTop + 8, 1.35f, 1.35f, palette.white);
                    const auto point = [&](float x, float y) { return D2D1::Point2F(iconLeft + x, iconTop + y); };
                    ui_.target->DrawLine(point(4, 14), point(8, 11), ui_.brush.Get(), 1.2f);
                    ui_.target->DrawLine(point(8, 11), point(10, 12.5f), ui_.brush.Get(), 1.2f);
                    ui_.target->DrawLine(point(10, 12.5f), point(13, 9), ui_.brush.Get(), 1.2f);
                    ui_.target->DrawLine(point(13, 9), point(16, 12), ui_.brush.Get(), 1.2f);
                } else if (item->page == Page::WallpaperSettings) {
                    ui_.SetBrush(palette.white);
                    for (const float side : {-1.f, 1.f}) {
                        const float cy = iconTop + 10.f + side * 3.5f;
                        const float cx = iconLeft + 10.f - side * 2.f;
                        ui_.target->DrawLine({iconLeft + 3.5f, cy}, {cx - 2.f, cy}, ui_.brush.Get(), 1.25f);
                        ui_.target->DrawLine({cx + 2.f, cy}, {iconLeft + 16.5f, cy}, ui_.brush.Get(), 1.25f);
                        ui_.target->DrawEllipse(D2D1::Ellipse({cx, cy}, 2.f, 2.f), ui_.brush.Get(), 1.25f);
                    }
                } else if (item->page == Page::Performance) {
                    const auto center = D2D1::Point2F(iconLeft+10, iconTop+11);
                    ui_.SetBrush(palette.white);
                    ui_.target->DrawEllipse(D2D1::Ellipse(center,6.3f,6.3f),ui_.brush.Get(),1.3f);
                    ui_.FillRect(iconLeft+3,iconTop+14,iconLeft+17,iconTop+18,D2D1::ColorF(item->color));
                    ui_.FillEllipse(center.x,center.y,1.35f,1.35f,palette.white);
                    ui_.target->DrawLine(center,D2D1::Point2F(center.x+3.5f,center.y-3),ui_.brush.Get(),1.45f);
                } else if (item->page == Page::Island) {
                    ui_.DrawRoundRect(iconLeft + 4, iconTop + 5.5f, iconLeft + 16, iconTop + 14.5f, 1.5f, palette.white, 1.1f);
                    ui_.FillRoundRect(iconLeft + 6, iconTop + 11.5f, iconLeft + 14, iconTop + 13, 0.75f, palette.white);
                } else if (item->page == Page::Taskbar) {
                    ui_.DrawRoundRect(iconLeft + 3, iconTop + 4, iconLeft + 17, iconTop + 16, 1.5f, palette.white, 1.2f);
                    ui_.FillRoundRect(iconLeft + 4.5f, iconTop + 12, iconLeft + 15.5f, iconTop + 14.5f, .7f, palette.white);
                } else if (item->page == Page::Dock) {
                    ui_.DrawRoundRect(iconLeft + 2.5f, iconTop + 10, iconLeft + 17.5f, iconTop + 16, 2.f, palette.white, 1.1f);
                    for (int icon = 0; icon < 3; ++icon)
                        ui_.FillRoundRect(iconLeft + 4.3f + icon * 4.f, iconTop + 7.5f,
                            iconLeft + 7.1f + icon * 4.f, iconTop + 12.5f, .8f, palette.white);
                } else if (item->page == Page::Todos) {
                    const auto point = [&](float x, float dy) { return D2D1::Point2F(iconLeft + x, iconTop + dy); };
                    ui_.SetBrush(palette.white);
                    ui_.target->DrawLine(point(4.5f, 10), point(8.5f, 14), ui_.brush.Get(), 2.f);
                    ui_.target->DrawLine(point(7.8f, 14), point(15.6f, 5.8f), ui_.brush.Get(), 2.f);
                } else if (item->page == Page::DesktopWidgets) {
                    for (float x : {3.4f, 10.9f}) for (float offset : {3.4f, 10.9f})
                        ui_.DrawRoundRect(iconLeft + x, iconTop + offset, iconLeft + x + 5.7f,
                            iconTop + offset + 5.7f, 1.4f, palette.white, 1.2f);
                } else {
                    ui_.Text(L"⚙", ui_.centered.Get(), iconLeft, iconTop, iconLeft + 20, iconTop + 20, palette.white);
                }
                ui_.Text(Tr(item->title), ui_.body.Get(), iconLeft + 28.0f, y,
                    right - 8.0f, bottom, NavigationTextColor(y, rowHeight, palette.text, palette.white));
            }
        }
        ui_.target->PopAxisAlignedClip();
    }

    void PaintNavigationSelection(float height, float sidebar);

    void PaintToolbar(float sidebar, float width);

    float PageHeight() const;

    lume::remake::PageBounds Bounds() const;

    void RefreshPage();

    float MaterialEntryTop() const;

    float UserDataEntryTop() const;

    float MaxPageScroll() const;

    int ContentRowAt(float x, float y) const;

    void OpenLanguageMenu();

    void SetLanguage(const char* language);

    void SetAutostart(bool enabled);

    bool SavePerformance(const lume::remake::PerformancePage::Settings& settings);

    std::wstring LanguageName() const;

    std::wstring ApplicationSettingsErrorMessage() const;

    void StartNameEdit(float center, const std::wstring& value, lume::remake::InlineNameEditor::Save save);

    void EditIslandNumber(float center, int current, int low, int high, lume::remake::SettingsRows::Commit commit);

    void EditOrganizerName(float center);

    void ActivateContentRow(int row);

    bool HandleContentKey(WPARAM key);

    void PaintFocus(int index, float left, float top, float right, float bottom);

    void PaintGeneral(float left, float right);

    void PaintAboutRow(const wchar_t* label, const std::wstring& value, float left, float top, float right);

    void PaintAbout(float left, float right);

    void PaintPage(float width, float sidebar);

    void UseSystemCorners();

    void FinishPageTransition();

    void RefreshMotionPreference();

    ComPtr<ID2D1Bitmap> CapturePage(float fromTop);

    void StartPageTransition(int direction);

    void UpdateAnimationTimer();

    void Paint();

    void RefreshClockWeather();
    void RequestLocation();

    bool HitLocationNotice(float x, float y) const;

    void PaintLocationNotice(const Palette& palette);

    void PaintSettings(float width, float height, float sidebar, const Palette& palette);

    LRESULT HitTest(LONG screenX, LONG screenY) const;

    void OnClick(int x, int y);

    void SelectItem(Page page);
    void GoBack();
    void GoForward();

    void ExitWallpaper();

    void SyncIslandFeatures(bool visible);

    void SyncTodoVisibility(bool visible);

    void WarmWallpaper();

    void SyncWallpaperVisibility(bool visible);

    void ShowPage(int direction = 1);

    static LRESULT CALLBACK SearchSubclass( HWND edit, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR data);

    void ResetRenderTarget();

    void ScrollAtCursor(short wheelDelta, POINT cursor);

    HINSTANCE instance_ = nullptr;
    SettingsTray tray_;
    HWND hwnd_ = nullptr;
    HWND searchEdit_ = nullptr;
    HWND wallpaperSearchEdit_ = nullptr;
    RECT wallpaperSearchBounds_{};
    HFONT searchFont_ = nullptr;
    int searchLineHeight_ = 0;
    UINT searchFontDpi_ = 0;
    std::string searchFontLanguage_;
    HBRUSH searchBrush_ = nullptr;
    lume::remake::LocalProbe probe_;
    lume::remake::SettingsCanvas ui_;
    std::string textRenderingLanguage_ = "zh-CN";
    bool noticeOpen_ = false;
    std::unique_ptr<lume::shell::ApplicationSettingsSession> applicationSettings_;
    // Declared in this order so the page (which holds a session reference) dies first.
    std::unique_ptr<lume::shell::DesktopIconsSession> desktopIcons_;
    std::unique_ptr<lume::remake::DesktopIconsPage> desktopIconsPage_;
    lume::application_settings::Preferences applicationSettingsPreferences_;
    std::wstring applicationSettingsState_;
    std::string applicationSettingsError_;
    bool applicationSettingsBusy_ = false;
    bool savingPerformance_ = false;
    lume::remake::AboutInfo aboutInfo_;
    ComPtr<IWICImagingFactory> wicFactory_;
    ComPtr<ID2D1Bitmap> outgoingPage_;
    int focusedRow_ = -1;
    std::wstring searchText_;
    lume::remake::Navigation navigation_;
    Tour tour_;
    float tourScrollFrom_ = 0;
    bool tourPending_ = false;
    lume::remake::WindowCorners windowCorners_;
    lume::remake::SearchSurface searchSurface_;
    lume::remake::InlineNameEditor nameEditor_;
    lume::remake::SearchSurface wallpaperSearchSurface_;
    lume::platform::windows::LayeredSurface surface_;
    bool layered_ = true;
    bool animationsEnabled_ = true, animationTimerRunning_ = false;
    lume::platform::windows::FrameClock animationClock_;
    MotionValue::TimePoint frameTime_{}, lastNavigationFrame_{};
    MotionValue pageTransition_{1.f}, navigationTop_, navigationHeight_, navigationOpacity_;
    MotionValue windowButtonHover_{0.f};
    float pageDirection_ = 1.f;
    lume::remake::MaterialSettings materialSettings_;
    lume::platform::windows::MenuStyleSettings menuStyleSettings_;
    lume::remake::TaskbarController taskbar_;
    lume::remake::TaskbarPage taskbarPage_{taskbar_};
    lume::remake::DockController dock_;
    lume::remake::DockPage dockPage_{dock_, materialSettings_};
    lume::remake::TimeWidgetController timeWidget_;
    lume::remake::TimeWidgetPage timeWidgetPage_{timeWidget_, materialSettings_};
    lume::remake::DesktopWidgetController desktopWidgets_;
    lume::remake::IslandTodos islandTodos_{desktopWidgets_};
    lume::remake::LocationPage locationPage_{desktopWidgets_};
    bool locationNotice_ = false;
    std::array<std::unique_ptr<lume::remake::DesktopWidgetPage>,
        static_cast<size_t>(Widget::Organizer) + 1> widgetPages_;
    lume::remake::DesktopWidgetCatalogPage desktopWidgetCatalogPage_{
        [this](Widget component) { SelectItem(PageForWidget(component)); },
        [this](Widget component) {
            return component == Widget::Time ? timeWidget_.Settings().enabled : desktopWidgets_.Enabled(component);
        },
        [this](Widget component, bool enabled) {
            if (component == Widget::Time)
                return timeWidget_.Apply(enabled ? lume::ui::PageCommand::ClockEnable : lume::ui::PageCommand::ClockDisable)
                    && timeWidget_.Settings().enabled == enabled;
            return desktopWidgets_.Toggle(component, enabled);
        }};
    lume::platform::windows::desktop_level::Watcher desktopLevelWatcher_;
    bool desktopLevelWatcherStarted_ = false;
    lume::remake::MaterialPage materialPage_{materialSettings_, menuStyleSettings_};
    lume::remake::UserStoragePage userStoragePage_{
        [](bool wallpaper) {
            return lume::remake::UserStoragePage::Folder{userStorage.Directory(wallpaper),
                userStorage.Pending(wallpaper), userStorage.MoveFailed(wallpaper)};
        },
        [this](const std::filesystem::path& folder) {
            std::error_code ec;
            return folder.is_absolute() && std::filesystem::is_directory(folder, ec) &&
                reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
        },
        [this](bool wallpaper, const std::filesystem::path& initial) {
            return ChangeStorageFolder(hwnd_, wallpaper, initial, textRenderingLanguage_);
        }};
    lume::remake::PerformancePage performancePage_{applicationSettingsPreferences_.performanceSettings,
        [this](const auto& settings) { return SavePerformance(settings); }};
    lume::remake::IslandController island_;
    lume::remake::IslandPage islandPage_{island_, [this] { SelectItem(Page::IslandWidgets); },
        [this] { SelectItem(Page::IslandFeatures); }};
    std::wstring numericError_;
    lume::remake::IslandFeaturesPage islandFeaturesPage_{island_, [this](float center, int value, int low, int high, auto commit) {
        EditIslandNumber(center, value, low, high, std::move(commit));
    }};
    bool islandFeaturesVisible_ = false;
    lume::remake::IslandWidgetsPage islandWidgetsPage_{island_, wicFactory_, {}};
    lume::remake::SettingsPage* activePage_ = nullptr;
    float sidebarScroll_ = 0.0f;
    float pageScroll_ = 0.0f;
    lume::remake::TodoPage todoPage_{desktopWidgets_, pageScroll_, [this](float top) { return CapturePage(top); }};
    Page wallpaperReturn_ = Page::General;
    lume::remake::WallpaperWindow wallpaperWindow_;
    lume::remake::WallpaperController wallpaper_;
    lume::remake::WallpaperPlaylist wallpaperPlaylist_{wallpaper_};
    lume::remake::WallpaperSettingsPage wallpaperSettingsPage_{wallpaper_, wallpaperPlaylist_, [this] {
        SelectItem(Page::Wallpaper);
        wallpaperPage_.PickForPlaylist();
        RefreshPage();
    }};
    lume::remake::WallpaperPage wallpaperPage_{wallpaper_, materialSettings_, pageScroll_, [this](bool open) {
        if (open) SelectItem(Page::WallpaperPreview);
        else ExitWallpaper();
    }, [this](float top) { return CapturePage(top); }, wallpaperPlaylist_,
        [this] { return ConfirmNotice(NoticeKind::RemoveWallpaper); }};
    bool active_ = true;
    bool startupDisabled_ = false;
    bool maximizedFitPending_ = false;
    bool searchFocused_ = false;
    bool languagePopupOpen_ = false;
};

}  // namespace lume::remake::settings_shell_detail
