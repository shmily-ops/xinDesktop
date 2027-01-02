#include "apps/settings-shell/settings_shell_impl.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include <string>

using namespace lume::remake::settings_shell_detail;

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    lume::platform::windows::NameCurrentThread(L"Lume.UI");
    const auto launch = lume::platform::windows::CurrentShellLaunch();
    const bool trayOnly = launch.kind == lume::platform::windows::ShellLaunchKind::TrayOnly;
    // A previously registered logon task can outlive the Task Manager switch.
    if (trayOnly && lume::platform::windows::RunEntryDisabledByUser(StartupName)) return 0;
    const HANDLE mutex = CreateMutexW(nullptr, FALSE, WindowMutex);
    if (!mutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // The Run entry and the logon task can arrive together. Neither should
        // raise a hidden instance; only an interactive launch requests a window.
        if (!trayOnly) {
            for (int attempt = 0; attempt < 60; ++attempt) {
                if (HWND existing = FindWindowW(WindowClassName, nullptr)) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(existing, &pid);
                    if (pid) AllowSetForegroundWindow(pid);
                    PostMessageW(existing, SettingsTray::Open, 0, 0);
                    break;
                }
                Sleep(50);
            }
        }
        CloseHandle(mutex);
        return 0;
    }
    // Clear runtime SetSystemCursor overrides left by older pointer-theme
    // sessions. Never reload while a fullscreen game is active: a game caches
    // its hardware cursor handle, and SPI_SETCURSORS invalidates it.
    QUERY_USER_NOTIFICATION_STATE notificationState = QUNS_ACCEPTS_NOTIFICATIONS;
    const bool fullscreenActive = SUCCEEDED(SHQueryUserNotificationState(&notificationState)) &&
        (notificationState == QUNS_BUSY || notificationState == QUNS_RUNNING_D3D_FULL_SCREEN ||
         notificationState == QUNS_PRESENTATION_MODE);
    if (!fullscreenActive) SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    int result = 1;
    if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        privateSettings = PrivateSettingsDirectory();
        if (!privateSettings.empty()) {
            lume::platform::windows::diag::Initialize(privateSettings.parent_path() / L"logs");
            lume::platform::windows::diag::InstallCrashHandler();
            lume::platform::windows::diag::Log("shell", std::string("IceShell starting, trayOnly=") +
                (trayOnly ? "true" : "false"));
        }
        const auto program = ExecutableDirectory();
        legacyRoots = lume::platform::windows::GetLegacyProfileRoots(program.wstring());
        const auto originalLocation = [](bool wallpaper) -> std::optional<std::filesystem::path> {
            if (legacyRoots.settings.empty()) return std::nullopt;
            if (!wallpaper) return std::filesystem::u8path(legacyRoots.customData);
            return lume::remake::LegacyWallpaperPaths::Preferred(std::filesystem::u8path(legacyRoots.settings));
        };
        if (privateSettings.empty() ||
            !userStorage.Initialize(program, privateSettings.parent_path(), true, originalLocation)) {
            if (!trayOnly)
                MessageBoxW(nullptr, L"无法打开用户数据或壁纸目录。请检查存储位置和访问权限，然后重新启动 ice。",
                    L"ice", MB_OK | MB_ICONWARNING);
            CoUninitialize();
            CloseHandle(mutex);
            return 1;
        }
        const auto& currentSettings = userStorage.Directory(false);
        upgradeProfile = lume::remake::PrepareUpgradeProfile({
            std::filesystem::u8path(legacyRoots.settings), currentSettings, {}, {}, false, false,
            privateSettings});
        lume::remake::InstallFactoryProfile(currentSettings, userStorage.Directory(true),
            program / L"ui" / L"assets" / L"factory-profile");
        std::optional<bool> savedAutostart;
        lume::platform::windows::LocalSettingsFileStore startupFiles;
        std::string startupPreferences;
        if (startupFiles.ReadBounded((currentSettings / L"application-settings.json").u8string(),
                65536, startupPreferences)) {
            const auto decoded = lume::application_settings::DecodePreferences(startupPreferences);
            if (decoded.error.empty()) savedAutostart = decoded.preferences.autostart;
        }
        if (upgradeProfile.CanRestore(L"application-settings.json")) {
            const auto startupUpgrade = lume::remake::PrepareStartupUpgrade(
                lume::platform::windows::ApplicationSettingsExecutablePath(), savedAutostart);
            startupUpgradeError = startupUpgrade.error;
            if (!startupUpgrade.ok && !trayOnly)
                MessageBoxW(nullptr, L"开机启动接续未完成，原启动项已保留。退出后重新打开 ice 可重试。",
                    L"ice", MB_OK | MB_ICONWARNING);
        }
        if (trayOnly && lume::platform::windows::RunEntryDisabledByUser(StartupName)) {
            CoUninitialize();
            CloseHandle(mutex);
            return 0;
        }
        const bool defaultsReady = lume::remake::ApplyDesktopDefaults120(currentSettings, upgradeProfile);
        if (!trayOnly && !upgradeProfile.settingsError.empty())
            MessageBoxW(nullptr, L"部分旧版设置未能读取，原文件已保留。退出后重新打开 ice 可重试。",
                L"ice", MB_OK | MB_ICONWARNING);
        else if (!defaultsReady && !trayOnly)
            MessageBoxW(nullptr, L"部分桌面设置未能更新，原设置已保留。退出后重新打开 ice 可重试。",
                L"ice", MB_OK | MB_ICONWARNING);
        SetCurrentProcessExplicitAppUserModelID(L"Lumedesktop.Settings");
        {
            SettingsShell shell(instance);
            result = shell.Run(showCommand, trayOnly);
        }
        CoUninitialize();
    }
    CloseHandle(mutex);
    return result;
}
