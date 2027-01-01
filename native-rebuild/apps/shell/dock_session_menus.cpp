// Dock menu, collection and drop command methods split out of dock_session.cpp.
#include "apps/shell/dock_session_impl.h"

namespace lume::shell {

void DockSession::Impl::ExecuteIconMenu(const PendingMenu& menu, MenuAction action) {
        using A = MenuAction;
        if (stopped || !ready || !(menu.options.actions & DockShellMenuBit(action)) || !UseMenuOwner(menu.owner)) return;
        const auto& item = menu.item;
        if (menu.FromLaunchpad() && action != A::RenameItem) {
            if (action == A::Open) {
                launchpad.Hide();
                OpenOrganizerTarget(OrganizerWide(item.path));
                return;
            }
            const UINT command = action == A::Pin ? Pin : action == A::Unpin ? Unpin :
                action == A::RemoveFromLaunchpad ? RemoveAdded :
                action == A::RemoveFromCollection ? RemoveFromCollectionCommand : Reveal;
            ApplyEntryMenu(command, item.path, menu.collection);
            return;
        }
        if (action == A::Open) {
            const auto key = dock::MotionKey(item);
            const auto found = std::find_if(items.begin(), items.end(), [&](const auto& entry) { return dock::MotionKey(entry) == key; });
            if (found != items.end())
                Activate(static_cast<std::size_t>(found - items.begin()), {nullptr, GetForegroundWindow()});
            return;
        }
        if (action == A::RenameItem) {
            const auto source = ContextPath(item);
            if (source.empty() || !organizer::NormalizeLocalPath(OrganizerUtf8(source))) return;
            ItemRenameDialog::Show(menu.owner, source, dock_ui::English(), [this, source](const std::wstring& edited) {
                if (stopped || !ready) return false;
                const auto attributes = GetFileAttributesW(source.c_str());
                const bool shortcut = attributes != INVALID_FILE_ATTRIBUTES &&
                    !(attributes & FILE_ATTRIBUTE_DIRECTORY) && LnkPath(std::filesystem::path(source));
                const auto target = ItemRenameTarget(source, edited, shortcut);
                if (!target) { error = "invalid"; return false; }
                return *target == source || RemapItemPaths(OrganizerUtf8(source), OrganizerUtf8(*target), true);
            }, dock_ui::Language() == "zh-TW");
            if (menu.FromLaunchpad()) launchpad.Refresh();
            return;
        }
        if (item.kind == dock::Kind::Collection && dock::IsCollectionKey(item.path)) {
            const auto id = item.path.substr(11);
            if (const auto* group = dock::FindCollection(prefs, id)) {
                if (action == A::RenameCollection) {
                    const auto title = group->title;
                    if (!collectionPopup.Visible() || popupId != id) ShowCollection(id);
                    collectionPopup.BeginRename(id, title);
                } else if (action == A::DeleteCollection) DeleteCollection(id);
            }
            return;
        }
        UINT command = 0;
        switch (action) {
        case A::Pin: command = Pin; break;
        case A::Unpin: command = Unpin; break;
        case A::CloseWindow: command = CloseWindow; break;
        case A::EndTask: command = EndTaskCommand; break;
        case A::Settings: command = Settings; break;
        case A::NewCollection: command = NewCollectionCommand; break;
        case A::CloseDock: command = Close; break;
        case A::NoneMaterial: command = NoMaterial; break;
        case A::Liquid: command = Liquid; break;
        case A::Frosted: command = Frosted; break;
        case A::Acrylic: command = IceWidgetMenu::AcrylicCommand; break;
        case A::AddStartMenu: command = IceWidgetMenu::AddStartMenu; break;
        case A::Reveal: RevealPath(item.path); return;
        default: return;
        }
        ApplyDockMenuCommand(command, item, menu.point);
    }

void DockSession::Impl::LocalIconMenu(PendingMenu menu) {
        if (stopped || !ready || !UseMenuOwner(menu.owner)) return;
        const auto root = CreatePopupMenu();
        if (!root) return;
        constexpr UINT base = 0x8100;
        UINT command = 0;
        const bool rename = (menu.options.actions & DockShellMenuBit(MenuAction::RenameItem)) != 0;
        if (rename) AppendMenuW(root, MF_STRING, base + static_cast<UINT>(MenuAction::RenameItem),
                              dock_ui::Text(L"重命名\tF2", L"重新命名\tF2", L"Rename\tF2"));
        if (AppendDockShellMenu(root, menu.options, base)) {
            lume::platform::windows::ForegroundLease foreground;
            foreground.Record(menu.owner);
            foreground.Activate();
            renameMenuKey = false;
            const auto filter = rename ? SetWindowsHookExW(WH_MSGFILTER, RenameMenuFilter, nullptr, GetCurrentThreadId()) : nullptr;
            command = TrackPopupMenuEx(root, TPM_RETURNCMD | TPM_RIGHTBUTTON, menu.point.x, menu.point.y, menu.owner, nullptr);
            foreground.Release();
            if (filter) UnhookWindowsHookEx(filter);
            if (renameMenuKey && rename) command = base + static_cast<UINT>(MenuAction::RenameItem);
            if (IsWindow(menu.owner)) PostMessageW(menu.owner, WM_NULL, 0, 0);
        }
        DestroyMenu(root);
        if (command >= base && command <= base + static_cast<UINT>(MenuAction::Last))
            ExecuteIconMenu(menu, static_cast<MenuAction>(command - base));
    }

void DockSession::Impl::FinishDockShellMenu(UINT_PTR token, MenuAction action) {
        if (!pendingMenu || pendingMenu->token != token) return;
        auto menu = std::move(*pendingMenu);
        pendingMenu.reset();
        if (action == MenuAction::Unavailable) {
            menu.options.actions |= DockShellMenuBit(MenuAction::Open);
            LocalIconMenu(std::move(menu));
        } else {
            ExecuteIconMenu(menu, action);
        }
    }

bool DockSession::Impl::LocalExistingPath(const std::wstring& path) const {
        return !path.empty() && organizer::NormalizeLocalPath(OrganizerUtf8(path)) &&
               GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }

bool DockSession::Impl::CanEndTask(const dock::Item& item) const {
        const auto program = item.runningProgram.empty() ? item.path : item.runningProgram;
        if (program.empty() || item.kind == dock::Kind::Lume || IsLumePath(program)) return false;
        auto inspection = OrganizerWide(program);
        if (inspection.empty()) return false;
        if (LnkPath(std::filesystem::path(inspection))) {
            const auto target = OrganizerWide(dock_sources::ShortcutTarget(program));
            if (!target.empty()) inspection = target;
        }
        const auto filename = std::filesystem::path(inspection).filename().wstring();
        static constexpr const wchar_t* blocked[] = {
            L"explorer.exe", L"ShellExperienceHost.exe", L"StartMenuExperienceHost.exe",
            L"SearchHost.exe", L"SearchApp.exe", L"TextInputHost.exe",
            L"ApplicationFrameHost.exe", L"RuntimeBroker.exe", L"sihost.exe",
            L"dwm.exe", L"csrss.exe", L"winlogon.exe"
        };
        for (const auto* name : blocked)
            if (!filename.empty() && _wcsicmp(filename.c_str(), name) == 0) return false;
        wchar_t self[32768]{};
        if (GetModuleFileNameW(nullptr, self, static_cast<DWORD>(sizeof(self) / sizeof(self[0]))) > 0 &&
            pathKey(OrganizerUtf8(self)) == pathKey(program)) return false;
        return true;
    }

void DockSession::Impl::LaunchDockItem(const dock::Item& item) {
        if (item.kind == dock::Kind::Pinned) {
            const auto launch = dock_sources::RepairDockTarget(item.path);
            if (dock_sources::IsWindowsSettings(launch)) {
                OpenOrganizerTarget(L"ms-settings:");
                SetTimer(helper, SettleTimer, 600, nullptr);
                return;
            }
            const auto dispatch = shortcutCache.LaunchPath(launch);
            if (!dispatch.empty()) OpenDesktopApplication(OrganizerWide(dispatch));
            else OpenOrganizerTarget(OrganizerWide(launch));
        } else {
            OpenDesktopApplication(OrganizerWide(item.path));
        }
        SetTimer(helper, SettleTimer, 600, nullptr);
    }

void DockSession::Impl::OpenAppFromMenu(const dock::Item& item, bool newWindow) {
        const auto program = item.runningProgram.empty() ? item.path : item.runningProgram;
        const bool running = item.kind == dock::Kind::Running || item.running;
        const auto scope = item.kind == dock::Kind::Pinned ? dock_sources::MatchScope::Pin :
                                                             dock_sources::MatchScope::Running;
        const dock_sources::Activation click{nullptr, GetForegroundWindow()};
        if (!newWindow && running && !program.empty() &&
            dock_sources::ActivateProgram(program, prefs.animation, click, item.appId, scope)) {
            SetTimer(helper, SettleTimer, 600, nullptr);
            return;
        }
        LaunchDockItem(item);
    }

void DockSession::Impl::MinimizeAppWindows(const dock::Item& item) {
        const auto program = item.runningProgram.empty() ? item.path : item.runningProgram;
        const auto scope = item.kind == dock::Kind::Pinned ? dock_sources::MatchScope::Pin :
                                                             dock_sources::MatchScope::Running;
        for (const auto& window : dock_sources::ProgramWindowsFor(program, item.appId, scope)) {
            const HWND hwnd = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(window.handle));
            if (hwnd && IsWindow(hwnd) && IsWindowVisible(hwnd) && !IsIconic(hwnd))
                ShowWindow(hwnd, SW_MINIMIZE);
        }
        SetTimer(helper, SettleTimer, 400, nullptr);
    }

bool DockSession::Impl::CopyTextToClipboard(HWND owner, const std::wstring& text) const {
        if (text.empty() || !OpenClipboard(owner)) return false;
        EmptyClipboard();
        const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        bool copied = false;
        if (memory) {
            if (void* data = GlobalLock(memory)) {
                CopyMemory(data, text.c_str(), bytes);
                GlobalUnlock(memory);
                if (SetClipboardData(CF_UNICODETEXT, memory)) {
                    copied = true;
                    memory = nullptr;
                }
            }
            if (memory) GlobalFree(memory);
        }
        CloseClipboard();
        return copied;
    }

bool DockSession::Impl::InvokeShellVerb(const std::wstring& path, const wchar_t* verb) const {
        if (!LocalExistingPath(path)) return false;
        SHELLEXECUTEINFOW execute{};
        execute.cbSize = sizeof(execute);
        execute.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_FLAG_NO_UI;
        execute.hwnd = ActiveDock().Handle();
        execute.lpVerb = verb;
        execute.lpFile = path.c_str();
        execute.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&execute) != FALSE;
    }

void DockSession::Impl::ApplyDockAppMenuResult(const dock::Item& item, const IceGlassMenu::Result& result) {
        if (stopped || !ready || !result.command) return;
        const DockMenuAnchorScope anchor(ActiveDock().Handle(), ActiveDock().ScreenBounds(), prefs.edge);
        using C = AppMenuCommand;
        switch (static_cast<C>(result.command)) {
        case C::ActivateWindow: {
            const HWND window = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(result.window));
            if (window && IsWindow(window))
                dock_sources::ActivateWindow(result.window, prefs.animation,
                                             dock_sources::Activation{nullptr, GetForegroundWindow()});
            SetTimer(helper, SettleTimer, 40, nullptr);
            break;
        }
        case C::Open: OpenAppFromMenu(item, false); break;
        case C::NewWindow: OpenAppFromMenu(item, true); break;
        case C::Pin: {
            auto next = prefs;
            if (const auto path = PinPath(item.path);
                path && dock::Pin(next, *path, pathKey) == dock::Change::Changed)
                Update(next);
            break;
        }
        case C::Unpin: {
            auto next = prefs;
            if (item.kind == dock::Kind::Lume || IsLumePath(item.path)) {
                if (next.lumeVisible) { next.lumeVisible = false; Update(next); }
            } else if (dock::Unpin(next, item.path, pathKey) == dock::Change::Changed) {
                Update(next);
            }
            break;
        }
        case C::Reveal: {
            auto path = ContextPath(item);
            if (path.empty()) path = OrganizerWide(item.path);
            RevealPath(OrganizerUtf8(path));
            break;
        }
        case C::MinimizeAll: MinimizeAppWindows(item); break;
        case C::CloseAll: {
            const auto program = item.runningProgram.empty() ? item.path : item.runningProgram;
            const auto scope = item.kind == dock::Kind::Pinned ? dock_sources::MatchScope::Pin :
                                                                 dock_sources::MatchScope::Running;
            dock_sources::CloseProgram(program, item.appId, scope);
            SetTimer(helper, SettleTimer, 600, nullptr);
            break;
        }
        case C::EndTask: {
            if (!CanEndTask(item)) break;
            const auto program = item.runningProgram.empty() ? item.path : item.runningProgram;
            if (!options.verification) {
                const auto message = dock_ui::Text(
                    L"结束该应用的所有进程？未保存的数据可能丢失。",
                    L"結束該應用的所有處理程序？未儲存的資料可能遺失。",
                    L"End all processes for this app? Unsaved data may be lost.");
                const auto name = OrganizerWide(item.name);
                const auto question = name.empty() ? std::wstring(message) : name + L"\n\n" + message;
                const auto caption = dock_ui::Text(L"结束任务", L"結束工作", L"End task");
                if (MessageBoxW(ActiveDock().Handle(), question.c_str(), caption,
                                MB_OKCANCEL | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND) != IDOK)
                    break;
            }
            const auto scope = item.kind == dock::Kind::Pinned ? dock_sources::MatchScope::Pin :
                                                                 dock_sources::MatchScope::Running;
            dock_sources::EndTask(program, item.appId, scope);
            SetTimer(helper, SettleTimer, 600, nullptr);
            break;
        }
        case C::CopyPath: {
            auto path = ContextPath(item);
            if (path.empty()) path = OrganizerWide(item.path);
            CopyTextToClipboard(ActiveDock().Handle(), path);
            break;
        }
        case C::RunAsAdmin: InvokeShellVerb(ContextPath(item), L"runas"); break;
        case C::Properties: InvokeShellVerb(ContextPath(item), L"properties"); break;
        case C::OpenIce:
            if (openManager) openManager();
            else if (openSettings) openSettings();
            break;
        case C::DockSettings:
            if (openSettings) openSettings();
            break;
        case C::CloseDock: {
            auto next = prefs;
            if (next.enabled) { next.enabled = false; Update(next); }
            break;
        }
        }
    }

void DockSession::Impl::ApplyMenuMaterial(IceGlassMenu::Options& appearance) const {
        appearance.frosted = prefs.frosted && !prefs.transparent && !prefs.acrylic;
        appearance.acrylic = !prefs.transparent && prefs.acrylic;
        appearance.solid = false;
        // A transparent Dock has no glass of its own; context menus keep the
        // default liquid glass body so their text stays readable.
        if (prefs.transparent) appearance.frosted = false;
        appearance.reducedMotion = !prefs.animation;
        appearance.cornerRadius = 14.f;
    }

void DockSession::Impl::DockAppMenu(const dock::Item& item, HWND owner, POINT point) {
        if (!IsWindow(owner)) return;
        using Menu = IceGlassMenu;
        using MenuIcon = IceGlassMenu::Icon;
        using Command = AppMenuCommand;
        const bool running = item.kind == dock::Kind::Running || item.running;
        const bool pinned = item.kind == dock::Kind::Pinned;
        const bool iceItem = item.kind == dock::Kind::Lume || IsLumePath(item.path);
        const auto program = item.runningProgram.empty() ? item.path : item.runningProgram;
        const auto scope = pinned ? dock_sources::MatchScope::Pin : dock_sources::MatchScope::Running;

        std::vector<dock::ProgramWindow> windows;
        if (running && !program.empty())
            windows = dock_sources::ProgramWindowsFor(program, item.appId, scope);
        if (const HWND foreground = GetForegroundWindow()) {
            const auto active = std::find_if(windows.begin(), windows.end(), [&](const auto& window) {
                return window.handle == static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(foreground));
            });
            if (active != windows.end() && active != windows.begin())
                std::rotate(windows.begin(), active, active + 1);
        }
        const std::size_t windowCount = windows.size();
        if (windows.size() > 10) windows.resize(10);

        std::wstring title = OrganizerWide(item.name);
        if (title.empty()) title = dock_ui::Text(L"应用", L"應用", L"App");
        Menu::Options appearance;
        appearance.title = title;
        appearance.icon = Icon(item);
        ApplyMenuMaterial(appearance);
        if (running) {
            std::wstring subtitle = dock_ui::Text(L"运行中", L"執行中", L"Running");
            if (windowCount != 0) {
                subtitle += L" · " + std::to_wstring(windowCount) +
                    dock_ui::Text(L" 个窗口", L" 個視窗", L" windows");
            }
            appearance.subtitle = std::move(subtitle);
        }

        std::vector<Menu::Item> entries;
        auto add = [&](std::wstring label, Command command, MenuIcon icon = MenuIcon::None,
                       bool danger = false, std::uint64_t window = 0, bool checked = false) {
            Menu::Item entry;
            entry.label = std::move(label);
            entry.command = static_cast<int>(command);
            entry.window = window;
            entry.icon = icon;
            entry.enabled = true;
            entry.danger = danger;
            entry.checked = checked;
            entries.push_back(std::move(entry));
        };
        auto separator = [&] {
            if (entries.empty() || entries.back().separator) return;
            Menu::Item entry;
            entry.separator = true;
            entries.push_back(std::move(entry));
        };

        if (iceItem) {
            appearance.title = L"Ice";
            appearance.subtitle = running ? dock_ui::Text(L"运行中", L"執行中", L"Running") : std::wstring{};
            add(dock_ui::Text(L"打开 Ice 设置", L"開啟 Ice 設定", L"Open Ice settings"),
                Command::OpenIce, MenuIcon::Open);
            add(dock_ui::Text(L"Dock 设置", L"Dock 設定", L"Dock settings"),
                Command::DockSettings, MenuIcon::Properties);
            separator();
            add(dock_ui::Text(L"隐藏 Dock 图标", L"隱藏 Dock 圖示", L"Hide Dock icon"),
                Command::Unpin, MenuIcon::Unpin);
            add(dock_ui::Text(L"关闭 Dock", L"關閉 Dock", L"Close Dock"),
                Command::CloseDock, MenuIcon::Close);
            const auto result = Menu::Show(owner, point, appearance, std::move(entries));
            ApplyDockAppMenuResult(item, result);
            return;
        }

        const HWND foreground = GetForegroundWindow();
        for (const auto& window : windows) {
            auto windowTitle = OrganizerWide(window.title);
            if (windowTitle.empty()) windowTitle = title;
            const HWND handle = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(window.handle));
            add(std::move(windowTitle), Command::ActivateWindow, MenuIcon::None, false,
                window.handle, handle && handle == foreground);
        }
        if (!windows.empty()) separator();

        if (running && !windows.empty()) {
            add(dock_ui::Text(L"新窗口", L"新視窗", L"New window"), Command::NewWindow, MenuIcon::NewWindow);
        } else {
            add(dock_ui::Text(L"打开", L"開啟", L"Open"), Command::Open, MenuIcon::Open);
        }
        if (pinned)
            add(dock_ui::Text(L"从 Dock 移除", L"從 Dock 移除", L"Remove from Dock"), Command::Unpin, MenuIcon::Unpin);
        else
            add(dock_ui::Text(L"固定到 Dock", L"固定到 Dock", L"Pin to Dock"), Command::Pin, MenuIcon::Pin);

        const auto contextPath = ContextPath(item);
        const bool localFile = LocalExistingPath(contextPath);
        if (localFile)
            add(dock_ui::Text(L"打开文件所在位置", L"開啟檔案所在位置", L"Show in folder"),
                Command::Reveal, MenuIcon::Reveal);

        std::vector<Menu::Item> more;
        const std::wstring copyPath = contextPath.empty() ? OrganizerWide(item.path) : contextPath;
        if (!copyPath.empty()) {
            Menu::Item entry;
            entry.label = dock_ui::Text(L"复制路径", L"複製路徑", L"Copy path");
            entry.command = static_cast<int>(Command::CopyPath);
            entry.icon = MenuIcon::Copy;
            more.push_back(std::move(entry));
        }
        if (localFile) {
            Menu::Item runAs;
            runAs.label = dock_ui::Text(L"以管理员身份运行", L"以管理員身分執行", L"Run as administrator");
            runAs.command = static_cast<int>(Command::RunAsAdmin);
            runAs.icon = MenuIcon::Shield;
            more.push_back(std::move(runAs));
            Menu::Item properties;
            properties.label = dock_ui::Text(L"属性", L"屬性", L"Properties");
            properties.command = static_cast<int>(Command::Properties);
            properties.icon = MenuIcon::Properties;
            more.push_back(std::move(properties));
        }
        if (!more.empty()) {
            Menu::Item entry;
            entry.label = dock_ui::Text(L"更多操作", L"更多操作", L"More actions");
            entry.icon = MenuIcon::More;
            entry.children = std::move(more);
            entries.push_back(std::move(entry));
        }

        if (running && !windows.empty()) {
            separator();
            add(dock_ui::Text(L"最小化所有窗口", L"最小化所有視窗", L"Minimize all windows"),
                Command::MinimizeAll, MenuIcon::Minimize);
            add(dock_ui::Text(L"关闭所有窗口", L"關閉所有視窗", L"Close all windows"),
                Command::CloseAll, MenuIcon::Close);
        }
        if (running && CanEndTask(item)) {
            separator();
            add(dock_ui::Text(L"结束任务…", L"結束工作…", L"End task…"),
                Command::EndTask, MenuIcon::EndTask, true);
        }

        const auto result = IceGlassMenu::Show(owner, point, appearance, std::move(entries));
        ApplyDockAppMenuResult(item, result);
    }

void DockSession::Impl::DockBackgroundMenu(HWND owner, POINT point) {
        if (!IsWindow(owner)) return;
        using Menu = IceGlassMenu;
        using MenuIcon = IceGlassMenu::Icon;
        Menu::Options appearance;
        ApplyMenuMaterial(appearance);
        std::vector<Menu::Item> entries;
        auto add = [&](std::wstring label, int command, MenuIcon icon = MenuIcon::None) {
            Menu::Item entry;
            entry.label = std::move(label);
            entry.command = command;
            entry.icon = icon;
            entries.push_back(std::move(entry));
        };
        auto separator = [&] {
            if (entries.empty() || entries.back().separator) return;
            Menu::Item entry;
            entry.separator = true;
            entries.push_back(std::move(entry));
        };
        add(dock_ui::Text(L"新建收纳", L"新增收納", L"New collection"),
            static_cast<int>(NewCollectionCommand), MenuIcon::NewWindow);
        Menu::Item material;
        material.label = dock_ui::Text(L"材质设置", L"材質設定", L"Material settings");
        material.icon = MenuIcon::Properties;
        auto materialItem = [&](std::wstring label, int command, bool checked) {
            Menu::Item entry;
            entry.label = std::move(label);
            entry.command = command;
            entry.checked = checked;
            material.children.push_back(std::move(entry));
        };
        materialItem(dock_ui::Text(L"透明", L"透明", L"Transparent"),
                     static_cast<int>(NoMaterial), prefs.transparent);
        materialItem(dock_ui::Text(L"液态玻璃", L"液態玻璃", L"Liquid glass"),
                     static_cast<int>(Liquid), !prefs.frosted && !prefs.transparent && !prefs.acrylic);
        materialItem(dock_ui::Text(L"磨砂玻璃", L"磨砂玻璃", L"Frosted glass"),
                     static_cast<int>(Frosted), prefs.frosted && !prefs.transparent && !prefs.acrylic);
        materialItem(dock_ui::Text(L"亚克力", L"壓克力", L"Acrylic"),
                     static_cast<int>(IceWidgetMenu::AcrylicCommand), prefs.acrylic);
        entries.push_back(std::move(material));
        if (!prefs.showStartMenu)
            add(dock_ui::Text(L"添加开始菜单", L"新增開始功能表", L"Add Start menu"),
                static_cast<int>(IceWidgetMenu::AddStartMenu), MenuIcon::NewWindow);
        separator();
        add(dock_ui::Text(L"打开设置", L"開啟設定", L"Open settings"),
            static_cast<int>(Settings), MenuIcon::Open);
        add(dock_ui::Text(L"关闭 Dock", L"關閉 Dock", L"Close Dock"),
            static_cast<int>(Close), MenuIcon::Close);
        const auto result = Menu::Show(owner, point, appearance, std::move(entries));
        if (result.command) ApplyDockMenuCommand(static_cast<UINT>(result.command), std::nullopt, point);
    }

void DockSession::Impl::SubmitIconMenu(HWND owner, POINT point, const std::wstring& path, const dock::Item& item, DockShellMenuOptions commands, const std::string& collection) {
        if (++nextMenuToken == 0) ++nextMenuToken;
        PendingMenu menu{nextMenuToken, owner, point, item, commands, collection};
        if (!path.empty() && helper) {
            pendingMenu = menu;
            const auto submit = options.shellContextMenu ? options.shellContextMenu : ShowDockShellContextMenu;
            if (submit(owner, point, path, menu.options, helper, menu.token)) return;
            FinishDockShellMenu(menu.token, MenuAction::Unavailable);
        } else {
            LocalIconMenu(std::move(menu));
        }
    }

void DockSession::Impl::DockMenu(std::size_t index, POINT point) {
        trayRequests.Cancel();
        if (stopped || !ready) return;
        const DockMenuAnchorScope anchor(ActiveDock().Handle(), ActiveDock().ScreenBounds(), prefs.edge);
        // The modal menu pumps timers/settings updates, which may replace items.
        // Keep the clicked item's value alive until its command is handled.
        const auto item = index < items.size() ? std::optional<dock::Item>{items[index]} : std::nullopt;
        pendingMenu.reset();
        if (item && item->kind == dock::Kind::SystemTray) controlCenter.Close();
        if (item && item->kind == dock::Kind::StartMenu) {
            collectionPopup.Hide();
            OpenWindowsStart(true);
            return;
        }
        if (!item || item->kind == dock::Kind::Separator || item->kind == dock::Kind::Launchpad ||
            item->kind == dock::Kind::SystemTray || item->kind == dock::Kind::NotificationArea) {
            DockBackgroundMenu(ActiveDock().Handle(), point);
            return;
        }
        const bool dockAppItem = item &&
            (item->kind == dock::Kind::Pinned || item->kind == dock::Kind::Running ||
             item->kind == dock::Kind::Lume);
        if (dockAppItem) {
            DockAppMenu(*item, ActiveDock().Handle(), point);
            return;
        }
        if (!options.verification || options.shellContextMenu) {
            const auto owner = ActiveDock().Handle();
            const auto path = ContextPath(*item);
            SubmitIconMenu(owner, point, path, *item, IconMenuOptions(*item, !path.empty()));
            return;
        }
        if (item->kind == dock::Kind::Collection) { CollectionMenu(item->path.substr(11), ActiveDock().Handle(), point); return; }
        const bool onDock = item->kind == dock::Kind::Pinned || item->kind == dock::Kind::Lume;
        const UINT command = Menu([&] {
            return IceWidgetMenu::ShowDockItem(ActiveDock().Handle(), point, onDock, false, false,
                                                true, prefs.frosted, prefs.transparent,
                                                item->kind == dock::Kind::Running && !IsLumePath(item->path),
                                                prefs.showStartMenu, true, prefs.acrylic);
        });
        ApplyDockMenuCommand(command, item, point);
    }

void DockSession::Impl::ApplyDockMenuCommand(UINT command, const std::optional<dock::Item>& item, POINT point) {
        if (stopped || !ready) return;
        const DockMenuAnchorScope anchor(ActiveDock().Handle(), ActiveDock().ScreenBounds(), prefs.edge);
        if (command == IceWidgetMenu::DockAppearanceCommand || command == IceWidgetMenu::DockAnimationCommand) {
            const auto section = command == IceWidgetMenu::DockAppearanceCommand ?
                DockSettingsSection::Appearance : DockSettingsSection::Animation;
            if (options.openSectionSettings) options.openSectionSettings(section, ActiveDock().Handle(), point);
            else if (openSettings) openSettings();
            return;
        }
        if (RequestMenuMaterial(command)) return;
        auto next = prefs;
        switch (command) {
        case NewCollectionCommand: CreateNewCollection(true); break;
        case IceWidgetMenu::AddStartMenu:
            if (!next.showStartMenu) { next.showStartMenu = true; Update(next); }
            break;
        case Pin:
            if (item && IsLumePath(item->path)) { next.lumeVisible = true; Update(next); }
            else if (item && !item->path.empty()) {
                const auto path = PinPath(item->path);
                if (path && dock::Pin(next, *path, pathKey) == dock::Change::Changed) Update(next);
            }
            break;
        case Unpin:
            if (item && item->kind == dock::Kind::Lume) {
                next.lumeVisible = false;
                Update(next);
            } else if (item && !item->path.empty() &&
                       dock::Unpin(next, item->path, pathKey) == dock::Change::Changed) {
                Update(next);
            }
            break;
        case CloseWindow:
        case EndTaskCommand:
            if (item && (item->kind == dock::Kind::Running ||
                         (item->kind == dock::Kind::Pinned && item->running)) &&
                !IsLumePath(item->path)) {
                const auto program = item->runningProgram.empty() ? item->path : item->runningProgram;
                const auto scope = item->kind == dock::Kind::Pinned ? dock_sources::MatchScope::Pin :
                                                                       dock_sources::MatchScope::Running;
                if (command == CloseWindow) {
                    dock_sources::CloseProgram(program, item->appId, scope);
                } else {
                    if (!options.verification) {
                        const auto question = dock_ui::Text(
                            L"结束该应用的所有进程？未保存的数据可能丢失。",
                            L"結束該應用的所有處理程序？未儲存的資料可能遺失。",
                            L"End all processes for this app? Unsaved data may be lost.");
                        const auto caption = dock_ui::Text(L"结束任务", L"結束工作", L"End task");
                        if (MessageBoxW(ActiveDock().Handle(), question, caption,
                                        MB_OKCANCEL | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND) != IDOK)
                            break;
                    }
                    dock_sources::EndTask(program, item->appId, scope);
                }
            }
            SetTimer(helper, SettleTimer, 600, nullptr);
            break;
        case Liquid: next.acrylic = false; next.frosted = false; next.transparent = false; Update(next); break;
        case Frosted: next.acrylic = false; next.frosted = true; next.transparent = false; Update(next); break;
        case IceWidgetMenu::AcrylicCommand: next.acrylic = true; next.frosted = next.transparent = false; Update(next); break;
        case NoMaterial: next.acrylic = false; next.transparent = true; Update(next); break;
        case Settings: if (openSettings) openSettings(); break;
        case Close: next.enabled = false; Update(next); break;
        default: break;
        }
    }

void DockSession::Impl::EntryMenu(const dock::Entry& entry, POINT point) {
        if (stopped || !ready || !launchpad.Visible() || (pendingMenu && pendingMenu->FromLaunchpad())) return;
        if (entry.collection) {
            const UINT command = Menu([&] { return IceWidgetMenu::ShowLaunchpadCollection(launchpad.Handle(), point, true, OnDock(entry.collectionId)); });
            if (command == IceWidgetMenu::LaunchpadAddToDockCommand) { auto next = prefs; if (dock::PinCollection(next, entry.collectionId, pathKey) == dock::Change::Changed) Update(next); }
            else if (command == IceWidgetMenu::LaunchpadRemoveFromDockCommand) {
                auto next = prefs;
                next.dockCollections.erase(std::remove(next.dockCollections.begin(), next.dockCollections.end(), entry.collectionId), next.dockCollections.end());
                Update(next);
            }
            if (command == RenameCollectionCommand) {
                launchpad.BeginRename(entry.collectionId, entry.name);
            } else if (command == DeleteCollectionCommand) {
                DeleteCollection(entry.collectionId);
            }
            return;
        }
        const bool pinned = dock::IsPinned(prefs, entry.path, pathKey);
        const auto group = collectionId;
        const bool inCollection = !group.empty();
        if (!options.verification || options.shellContextMenu) {
            // Resolve real shortcuts and managed namespace links exactly as
            // the Dock does, but offer only actions belonging to this grid.
            const dock::Item item{dock::Kind::Pinned, entry.path, entry.name};
            const auto path = ContextPath(item);
            if (!path.empty()) {
                using A = MenuAction;
                DockShellMenuOptions commands;
                commands.english = dock_ui::English();
                commands.traditional = dock_ui::Language() == "zh-TW";
                commands.actions = DockShellMenuBit(pinned ? A::Unpin : A::Pin) | DockShellMenuBit(A::RemoveFromLaunchpad);
                if (inCollection) commands.actions |= DockShellMenuBit(A::RemoveFromCollection);
                if (!IsManagedShellLocationShortcut(entry.path)) {
                    commands.actions |= DockShellMenuBit(A::Reveal);
                    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
                        commands.actions |= DockShellMenuBit(A::RenameItem);
                }
                SubmitIconMenu(launchpad.Handle(), point, path, item, commands, group);
                return;
            }
        }
        const UINT command = Menu([&] {
            // Every launchpad item can be removed: added items leave the list,
            // desktop items are hidden from the launchpad (the file stays).
            return IceWidgetMenu::ShowDockItem(launchpad.Handle(), point, pinned, true, inCollection,
                false, false, false, false, true, false, false, !IsManagedShellLocationShortcut(entry.path));
        });
        ApplyEntryMenu(command, entry.path, group);
    }

void DockSession::Impl::ApplyEntryMenu(UINT command, const std::string& path, const std::string& group) {
        if (stopped || !ready || !launchpad.Visible()) return;
        auto next = prefs;
        const auto change = command == Pin ? dock::Pin(next, path, pathKey)
                          : command == Unpin ? dock::Unpin(next, path, pathKey)
                          : command == RemoveAdded ? dock::RemoveFromLaunchpad(next, path, dock_sources::DesktopPaths(), pathKey)
                          : command == RemoveFromCollectionCommand
                              ? dock::RemoveFromCollection(next, group, path, pathKey)
                          : dock::Change::Unchanged;
        if (command == Reveal) { launchpad.Hide(); RevealPath(path); return; }
        if (change == dock::Change::Limit) { error = "limit"; Changed(false); return; }
        if (change != dock::Change::Changed) return;
        Update(next);
        launchpad.Refresh();
    }

void DockSession::Impl::OpenEntry(const dock::Entry& entry) {
        if (!entry.collection) {
            OpenOrganizerTarget(OrganizerWide(entry.path));
            return;
        }
        if (const auto* collection = dock::FindCollection(prefs, entry.collectionId)) {
            collectionId = entry.collectionId;
            launchpad.SetCollection(collectionId, collection->title);
        }
    }

void DockSession::Impl::BackCollection() {
        if (collectionId.empty()) return;
        collectionId.clear();
        launchpad.SetCollection("", "");
    }

void DockSession::Impl::CreateNewCollection(bool onDock) {
        static unsigned sequence = 0;
        const std::string id = "c" + std::to_string(GetTickCount64()) + "_" + std::to_string(++sequence);
        auto next = prefs;
        const auto change = dock::CreateCollection(next, id,
            OrganizerUtf8(dock_ui::Text(L"新建收纳", L"新增收納", L"New collection")));
        if (change != dock::Change::Changed) { error = "limit"; Changed(false); return; }
        // A new collection is the user's current organizing target; put it at
        // the front instead of sorting its title after every existing item.
        next.order.insert(next.order.begin(), dock::CollectionKey(id));
        if (onDock && dock::PinCollection(next, id, pathKey) != dock::Change::Changed) return;
        if (!Apply(std::move(next))) { Changed(false); return; }
        Changed(true);
        launchpad.Refresh();
    }

void DockSession::Impl::DeleteCollection(const std::string& id) {
        auto next = prefs;
        const auto* existing = dock::FindCollection(prefs, id);
        const auto members = existing ? existing->paths : std::vector<std::string>{};
        const bool wasDock = OnDock(id);
        const auto change = dock::DeleteCollection(next, id);
        if (change == dock::Change::Limit) { error = "limit"; Changed(false); return; }
        if (change != dock::Change::Changed) return;
        if (wasDock) {
            std::size_t slot = 0;
            for (const auto& path : members) {
                if (dock::PinAt(next, path, slot, pathKey) == dock::Change::Limit) break;
                ++slot;
            }
        }
        if (!Apply(std::move(next))) { Changed(false); return; }
        Changed(true);
        if (collectionId == id) {
            collectionId.clear();
            launchpad.SetCollection("", "");
        }
        launchpad.Refresh();
    }

void DockSession::Impl::RenameCollectionEntry(const std::string& id, const std::string& title) {
        if (id.empty() || title.empty()) return;
        auto next = prefs;
        if (dock::RenameCollection(next, id, title) != dock::Change::Changed) return;
        if (!Apply(std::move(next))) { Changed(false); return; }
        Changed(true);
        if (collectionId == id) {
            if (const auto* collection = dock::FindCollection(prefs, id))
                launchpad.SetCollection(id, collection->title);
        }
        launchpad.Refresh();
    }

void DockSession::Impl::ArrangeLaunchpad(std::vector<std::string> order) {
        auto next = prefs;
        const auto change = collectionId.empty()
            ? dock::Arrange(next, std::move(order), pathKey)
            : dock::ArrangeCollection(next, collectionId, std::move(order), pathKey);
        if (change == dock::Change::Limit) { error = "limit"; Changed(false); return; }
        if (change != dock::Change::Changed) return;
        if (!Apply(std::move(next))) { Changed(false); return; }
        Changed(true);
        launchpad.Refresh();
    }

bool DockSession::Impl::MoveIntoCollection(const dock::Entry& entry, const std::string& id) {
        if (entry.collection || id.empty()) return false;
        return DropIntoCollection({entry.path}, id);
    }

bool DockSession::Impl::RemoveCollectionMember(const dock::Entry& entry) {
        if (collectionId.empty()) return false;
        auto next = prefs;
        if (dock::RemoveFromCollection(next, collectionId, entry.path, pathKey) != dock::Change::Changed) return false;
        if (!Apply(std::move(next))) { Changed(false); return false; }
        Changed(true);
        BackCollection();
        launchpad.Refresh();
        return true;
    }

bool DockSession::Impl::DropIntoCollection(const std::vector<std::string>& paths, const std::string& id) {
        auto next = prefs;
        const auto isLumePath = [this](const std::string& path) {
            return !lumePath.empty() && pathKey(path) == pathKey(lumePath);
        };
        const bool containsLume = std::any_of(paths.begin(), paths.end(), isLumePath);
        const auto change = OnDock(id) ? dock::MoveToDockCollection(next, id, paths, pathKey)
                                      : dock::AddToCollection(next, id, paths, pathKey);
        if (change == dock::Change::Limit) { error = "limit"; Changed(false); return false; }
        if (change != dock::Change::Changed) return false;
        if (containsLume) {
            next.lumeVisible = false;
            next.added.erase(std::remove_if(next.added.begin(), next.added.end(), isLumePath), next.added.end());
        }
        if (!Apply(std::move(next))) { Changed(false); return false; }
        Changed(true);
        launchpad.Refresh();
        UpdateIcons();
        return true;
    }

bool DockSession::Impl::DropPathsToLaunchpad(const std::vector<std::string>& paths) {
        auto next = prefs;
        const auto change = dock::Add(next, paths, pathKey);
        if (change == dock::Change::Limit) { error = "limit"; Changed(false); return false; }
        if (change != dock::Change::Changed) return false;
        if (!Apply(std::move(next))) { Changed(false); return false; }
        Changed(true);
        launchpad.Refresh();
        UpdateIcons();
        return true;
    }

void DockSession::Impl::Place(std::size_t index, std::size_t pinnedSlot, std::size_t lumePosition) {
        if (index >= items.size()) return;
        auto next = prefs;
        if (items[index].kind == dock::Kind::Lume) {
            if (lumePosition == DockWindow::None) { Refresh(true); return; }
            next.lumePosition = static_cast<int>(std::min(lumePosition, next.pinned.size()));
            if (next.lumePosition != prefs.lumePosition) Update(next);
            else Refresh(true);
            return;
        }
        if (items[index].kind != dock::Kind::Pinned && items[index].kind != dock::Kind::Running) {
            Refresh(true);
            return;
        }
        if (IsLumePath(items[index].path)) {
            next.lumeVisible = true;
            next.lumePosition = static_cast<int>(std::min(pinnedSlot, next.pinned.size()));
            if (!prefs.lumeVisible || next.lumePosition != prefs.lumePosition) Update(next);
            else Refresh(true);
            return;
        }
        auto path = items[index].path;
        if (items[index].kind == dock::Kind::Running) {
            const auto program = pathKey(path);
            const auto existing = std::find_if(items.begin(), items.end(), [&](const auto& item) {
                if (item.kind != dock::Kind::Pinned) return false;
                if (!item.appId.empty()) return item.appId == items[index].appId;
                return (pathKey(item.path) == program ||
                    (!item.target.empty() && pathKey(item.target) == program) ||
                    (!item.runningProgram.empty() && pathKey(item.runningProgram) == program));
            });
            if (existing != items.end()) {
                path = existing->path;
                if (existing->orderIndex < pinnedSlot) --pinnedSlot;
                if (lumePosition != DockWindow::None && existing->orderIndex < static_cast<std::size_t>(prefs.lumePosition)) --lumePosition;
            }
        }
        const auto pinnedPath = PinPath(path);
        if (!pinnedPath) { Refresh(true); return; }
        const auto change = dock::PinAt(next, *pinnedPath, pinnedSlot, pathKey);
        if (change == dock::Change::Limit) { error = "limit"; Changed(false); Refresh(true); return; }
        if (change == dock::Change::Invalid) { Refresh(true); return; }
        if (prefs.lumeVisible && lumePosition != DockWindow::None)
            next.lumePosition = static_cast<int>(std::min(lumePosition, next.pinned.size()));
        if (change == dock::Change::Changed || next.lumePosition != prefs.lumePosition)
            Update(next);
        else
            Refresh(true);
    }

bool DockSession::Impl::DropPaths(const std::vector<std::string>& paths, std::size_t slot) {
        auto next = prefs;
        bool changed = false;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            const auto change = dock::PinAt(next, paths[i], slot + i, pathKey);
            if (change == dock::Change::Limit) { error = "limit"; Changed(false); break; }
            changed |= change == dock::Change::Changed;
        }
        if (!changed) { Refresh(true); return false; }
        const bool saved = Apply(std::move(next));
        Changed(saved);
        return saved;
    }

void DockSession::Impl::Arrange(std::vector<std::string> order) {
        auto next = prefs;
        // An over-long arrangement keeps its first MaxOrder entries.
        if (dock::Arrange(next, std::move(order), pathKey) == dock::Change::Changed) Update(next);
    }

void DockSession::Impl::AddMenu(POINT point) {
        UINT command = IceWidgetMenu::ShowLaunchpadAdd(launchpad.Handle(), point);
        if (command == NewCollectionCommand) { CreateNewCollection(); return; }
        if (command != AddFiles) return;
        command = IceWidgetMenu::ShowLaunchpadAddKind(launchpad.Handle(), point);
        if (command != AddFiles && command != AddFolders) return;
        const auto paths = Choose(launchpad.Handle(), command == AddFolders);
        if (paths.empty()) return;
        auto next = prefs;
        const auto change = dock::Add(next, paths, pathKey);
        if (change == dock::Change::Limit) { error = "limit"; Changed(false); return; }
        if (change != dock::Change::Changed) return;
        Update(next);
        launchpad.Refresh();
        UpdateIcons();
    }
}  // namespace lume::shell
