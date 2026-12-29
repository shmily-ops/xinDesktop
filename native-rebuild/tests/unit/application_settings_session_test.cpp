#include "apps/shell/application_settings_session.h"
#include "vendor/nlohmann/json.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>

using namespace lume::application_settings;
using namespace lume::shell;
using namespace lume::ui;
namespace {
void Check(bool ok, const char* reason) {
    if (!ok) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}
struct File final : IPreferencesFile {
    FileRead value{ReadStatus::Loaded, R"({"version":1,"language":"en","balancedMode":false,"autostart":true})"};
    std::atomic<bool> fail{false};
    FileRead Read() override { return value; }
    bool WriteAtomically(const std::string& bytes) override {
        if (fail) return false;
        value = {ReadStatus::Loaded, bytes};
        return true;
    }
};
struct Startup final : IStartupRegistration {
    StartupEntry value;
    std::atomic<int> reads{0}, writes{0};
    bool Read(StartupEntry& out) override { ++reads; out = value; return true; }
    bool Write(const StartupEntry& entry) override { value = entry; ++writes; return true; }
};
struct Transport final : IUpdateTransport {
    std::atomic<int> calls{0};
    std::atomic<bool> entered{false}, exited{false}, release{false}, offline{false}, current{false};
    std::atomic<bool> throwOnFetch{false};
    ManifestResponse Fetch(const Cancellation& cancellation) override {
        ++calls; entered = true; exited = false;
        while (!release && !cancellation.cancelled) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        exited = true;
        if (cancellation.cancelled) return {{}, "update-cancelled"};
        if (throwOnFetch) throw std::runtime_error("transport failure");
        if (offline) return {{}, "update-offline"};
        if (current) return {R"({"version":"1.0.1"})", {}};
        // A newer manifest reaches the runtime compatibility check instead of the current-version shortcut.
        return {R"({"version":"99.0.0","downloadUrl":"https://lumedesktop.com/electron.exe"})", {}};
    }
};
template<class Predicate> bool Pump(Predicate done) {
    const auto start = GetTickCount64();
    while (!done()) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (GetTickCount64() - start > 3000) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}
nlohmann::json Json(const std::wstring& text) { return nlohmann::json::parse(text); }
using Performance = Preferences::PerformanceSettings;
Performance CustomPerformance(const char* fullscreen) {
    return {fullscreen, "pause", "pause", "pause", "ignore", true, "all", "foreground"};
}
ApplicationSettingsPageCommand PerformanceCommand(const Performance& settings) {
    ApplicationSettingsPageCommand command{ApplicationSettingsAction::PerformanceSettings};
    command.performanceSettings = settings;
    return command;
}
bool HasPerformance(const nlohmann::json& state, const Performance& settings) {
    return !state.contains("balancedMode") && state.at("performanceSettings") == nlohmann::json{
        {"fullscreenBehavior", settings.fullscreenBehavior}, {"focusBehavior", settings.focusBehavior},
        {"batteryBehavior", settings.batteryBehavior}, {"powerSaverBehavior", settings.powerSaverBehavior},
        {"remoteDesktopBehavior", settings.remoteDesktopBehavior}, {"restartAfterLockScreen", settings.restartAfterLockScreen},
        {"displayPausePolicy", settings.displayPausePolicy}, {"algorithm", settings.algorithm}};
}
void VerifyDataDirectoryChoice() {
    const auto owner = GetCurrentThreadId();
    const std::string active = "C:\\Lume\\Data", target = "D:\\我的数据";
    auto file = std::make_shared<File>();
    ApplicationSettingsOptions options;
    options.verification = true;
    options.testPorts = {file, std::make_shared<Startup>(), std::make_shared<Transport>(), L"C:\\Lume\\LumeShell.exe"};
    options.dataDirectory = active;
    options.dataDirectoryError = "data-move";
    std::string initial, next, saved;
    int calls = 0, notices = 0;
    options.testPorts.chooseDataDirectory = [&](const std::string& folder) {
        Check(GetCurrentThreadId() == owner, "folder picker stays on the UI thread");
        initial = folder;
        return next;
    };
    options.setDataDirectory = [&](const std::string& chosen, std::string& confirmed) -> std::string {
        Check(GetCurrentThreadId() != owner, "folder checks and persistence run off the UI thread");
        ++calls;
        if (chosen == "D:\\occupied") {
            confirmed = chosen;
            return "data-directory-conflict";
        }
        saved = confirmed = chosen == active ? std::string{} : target;
        return {};
    };
    ApplicationSettingsSession session(GetModuleHandleW(nullptr), options,
        [&](const std::wstring&) { ++notices; }, [](bool) { return true; });
    const auto pick = [&] { return session.HandlePage({ApplicationSettingsAction::ChooseDataDirectory}); };
    const auto original = session.State();
    Check(Json(original).at("dataDirectoryError") == "data-move" && pick() == original &&
          initial == active && !session.HasWork() && calls == 0, "picker cancellation preserves startup feedback");
    next = target + "\\";
    const auto saving = pick();
    Check(saving && Json(*saving).at("busy") && Pump([&] { return !session.HasWork(); }), "folder choice completes");
    const auto chosen = Json(session.State());
    Check(chosen.at("revision") > Json(*saving).at("revision") && !chosen.at("busy").get<bool>() &&
          chosen.at("dataDirectory") == active && chosen.at("pendingDataDirectory") == target &&
          !chosen.contains("dataDirectoryError") && saved == target && notices == 1,
          "publish confirmed folder separately from the active root and clear startup failure");
    next.clear();
    Check(Json(*pick()) == chosen && initial == target && calls == 1,
          "reopen at the pending location; cancel retains the accepted choice");
    next = "D:\\occupied";
    Check(pick() && Pump([&] { return !session.HasWork(); }), "folder conflict completes without locking the page");
    const auto failure = Json(session.State());
    Check(failure.at("revision") > chosen.at("revision") && failure.at("pendingDataDirectory") == target &&
          failure.at("dataDirectoryError") == "data-directory-conflict" && failure.at("error") == "",
          "failed replacement does not discard an earlier accepted move or overwrite preference errors");
    Check(session.HandlePage({ApplicationSettingsAction::Language, "zh-CN"}) &&
          Pump([&] { return !session.HasWork(); }) && session.Preferences().language == "zh-CN" &&
          Json(session.State()).at("pendingDataDirectory") == target &&
          Json(session.State()).at("dataDirectoryError") == "data-directory-conflict",
          "other settings remain editable and preserve the directory status");
    next = active;
    Check(pick() && Pump([&] { return !session.HasWork(); }) && saved.empty() &&
          !Json(session.State()).contains("pendingDataDirectory") && !Json(session.State()).contains("dataDirectoryError"),
          "reselecting the active root cancels the planned move");
    const auto beforeExit = notices;
    next = target;
    Check(pick().has_value(), "folder selection accepted immediately before exit");
    session.Shutdown();
    session.FlushPreferences();
    session.JoinShutdown();
    Check(saved == target && notices == beforeExit, "exit commits the accepted folder without a late UI notification");
}
void VerifyDefaultAutostartBoundary() {
    for (const bool verification : {false, true}) {
        auto file = std::make_shared<File>();
        file->value = {};
        auto startup = std::make_shared<Startup>();
        auto transport = std::make_shared<Transport>();
        ApplicationSettingsOptions options;
        options.verification = verification;
        options.testPorts = {file, startup, transport, L"C:\\Lume\\LumeShell.exe"};
        ApplicationSettingsSession session(GetModuleHandleW(nullptr), options, {}, [](bool) { return true; });
        Check(startup->reads == 0 && startup->writes == 0 && file->value.status == ReadStatus::Missing,
              "会话构造只读配置，不注册或持久化默认值");
        Check(session.Restore() && Pump([&] { return !session.HasWork(); }), "首次异步恢复完成");
        Check(Json(session.State()).at("error") == "" && transport->calls == 0,
              "默认恢复不触发更新网络且没有伪造注册错误");
        if (verification) {
            Check(startup->writes == 0 && file->value.status == ReadStatus::Missing &&
                  !session.Preferences().autostart, "验证模式即使注入可写端口也不尝试默认注册");
        } else {
            Check(startup->writes == 1 && session.Preferences().autostart &&
                  DecodePreferences(file->value.bytes).preferences.autostart,
                  "正常会话首次恢复真实开启并持久化默认值");
        }
        session.JoinShutdown();
    }
    auto disabled = std::make_shared<File>();
    disabled->value = {ReadStatus::Loaded, EncodePreferences({"zh-CN", true, false})};
    auto legacyStartup = std::make_shared<Startup>();
    legacyStartup->value = EnabledStartupEntry(L"\"C:\\Lume\\lume.exe\" -tray-only");
    ApplicationSettingsOptions legacyVerification;
    legacyVerification.verification = true;
    legacyVerification.testPorts = {disabled, legacyStartup, std::make_shared<Transport>(), L"C:\\Lume\\LumeShell.exe"};
    ApplicationSettingsSession legacySession(GetModuleHandleW(nullptr), legacyVerification, {}, [](bool) { return true; });
    Check(legacySession.Restore() && Pump([&] { return !legacySession.HasWork(); }) &&
          legacyStartup->writes == 0 && legacySession.Preferences().autostart &&
          !DecodePreferences(disabled->value.bytes).preferences.autostart,
          "验证模式不删除或迁移旧入口，只显示系统实际状态");
    legacySession.JoinShutdown();
    auto file = std::make_shared<File>();
    file->value = {};
    ApplicationSettingsOptions verification;
    verification.verification = true;
    verification.testPorts.preferencesFile = file;
    ApplicationSettingsSession session(GetModuleHandleW(nullptr), verification, {}, [](bool) { return true; });
    Check(session.Restore() && Pump([&] { return !session.HasWork(); }) &&
          !session.Preferences().autostart && Json(session.State()).at("error") == "" &&
          file->value.status == ReadStatus::Missing, "默认验证适配器保持只读隔离边界");
    auto deferredFile = std::make_shared<File>();
    deferredFile->value = {};
    auto deferredStartup = std::make_shared<Startup>();
    ApplicationSettingsOptions deferred;
    deferred.restoreStartup = false;
    deferred.testPorts = {deferredFile, deferredStartup, std::make_shared<Transport>(),
                          L"C:\\Lumedesktop\\LumeRemake.exe"};
    ApplicationSettingsSession deferredSession(GetModuleHandleW(nullptr), deferred, {}, [](bool) { return true; });
    Check(deferredSession.Restore() && Pump([&] { return !deferredSession.HasWork(); }) &&
          deferredStartup->writes == 0 && deferredFile->value.status == ReadStatus::Missing,
          "可选关闭首次启动时的默认自启补写");
    Check(deferredSession.HandlePage({ApplicationSettingsAction::Language, "en"}) &&
          Pump([&] { return !deferredSession.HasWork(); }) && deferredStartup->writes == 0 &&
          DecodePreferences(deferredFile->value.bytes).preferences.language == "en" &&
          !DecodePreferences(deferredFile->value.bytes).preferences.autostart,
          "关闭默认注册的会话只切换语言时保存真实的未注册自启状态");
    Check(deferredSession.HandlePage({ApplicationSettingsAction::Autostart, {}, true}) &&
          Pump([&] { return !deferredSession.HasWork(); }) && deferredStartup->writes == 1 &&
          deferredStartup->value.exists && DecodePreferences(deferredFile->value.bytes).preferences.autostart,
          "关闭启动恢复补写时仍允许用户显式开启自启");
    deferredSession.JoinShutdown();

    const auto remakeFile = std::make_shared<File>();
    remakeFile->value = {};
    const auto remakeStartup = std::make_shared<Startup>();
    ApplicationSettingsOptions remake;
    remake.startupValueName = remake.startupProductName = L"Lumedesktop";
    remake.testPorts = {remakeFile, remakeStartup, std::make_shared<Transport>(), L"C:\\Program Files\\LumeRemake\\LumeRemake.exe"};
    const auto tray = EnabledStartupEntry(L"\"C:\\Program Files\\LumeRemake\\LumeRemake.exe\" --tray-only");
    {
        ApplicationSettingsSession first(GetModuleHandleW(nullptr), remake, {}, [](bool) { return true; });
        Check(first.Restore() && Pump([&] { return !first.HasWork(); }) &&
              SameStartupEntry(remakeStartup->value, tray) && first.Preferences().autostart &&
              DecodePreferences(remakeFile->value.bytes).preferences.autostart,
              "Lumedesktop 首次启动默认注册静默登录命令");
        Check(first.HandlePage({ApplicationSettingsAction::Autostart, {}, false}) &&
              Pump([&] { return !first.HasWork(); }) && !remakeStartup->value.exists,
              "用户可主动关闭开机启动");
        Check(first.HandlePage({ApplicationSettingsAction::Language, "en"}) &&
              Pump([&] { return !first.HasWork(); }), "关闭后切换语言");
        first.JoinShutdown();
    }
    const int writes = remakeStartup->writes;
    ApplicationSettingsSession reopened(GetModuleHandleW(nullptr), remake, {}, [](bool) { return true; });
    Check(reopened.Restore() && Pump([&] { return !reopened.HasWork(); }) &&
          !reopened.Preferences().autostart && remakeStartup->writes == writes && !remakeStartup->value.exists,
          "重启尊重手动关闭，不重新注册");
    const auto custom = CustomPerformance("ignore");
    Check(reopened.HandlePage(PerformanceCommand(custom)) && Pump([&] { return !reopened.HasWork(); }) &&
          reopened.PerformanceSettings() == custom, "保存通用分组之外的性能偏好");
    const auto previous = remakeFile->value.bytes;
    const auto reset = [&] {
        return reopened.HandlePage({ApplicationSettingsAction::ResetLanguageAndAutostart}) &&
            Pump([&] { return !reopened.HasWork(); });
    };
    remakeFile->fail = true;
    Check(reset() && !remakeStartup->value.exists && !reopened.Preferences().autostart &&
          reopened.Preferences().language == "en" && remakeFile->value.bytes == previous,
          "恢复偏好失败时保留语言并回滚启动项");
    remakeFile->fail = false;
    Check(reset() && SameStartupEntry(remakeStartup->value, tray) && reopened.Preferences().autostart &&
          reopened.Preferences().language == Preferences{}.language, "重置偏好恢复语言与默认开启的自启");
    const auto persisted = DecodePreferences(remakeFile->value.bytes).preferences;
    Check(persisted.language == Preferences{}.language && persisted.autostart && persisted.performanceSettings == custom,
          "恢复偏好不修改已保存的性能设置");
    reopened.JoinShutdown();
}
void VerifyRuntimeErrorAtPageBoundary() {
    auto file = std::make_shared<File>();
    file->value = {ReadStatus::Loaded, EncodePreferences({})};
    file->fail = true;
    auto startup = std::make_shared<Startup>();
    auto transport = std::make_shared<Transport>();
    transport->current = true;
    ApplicationSettingsOptions options;
    options.verification = true;
    options.testPorts = {file, startup, transport, L"C:\\Lume\\LumeShell.exe"};
    const Performance confirmed{};
    const auto requested = CustomPerformance("ignore");
    auto runtime = confirmed;
    int calls = 0;
    bool expectMismatch = false;
    ApplicationSettingsSession session(GetModuleHandleW(nullptr), options, [&](const std::wstring& text) {
        if (expectMismatch) Check(Json(text).at("error") == "performance-rollback" && HasPerformance(Json(text), confirmed),
                                  "UI completion notifications retain unresolved runtime errors");
    }, [&](const Performance& settings) {
        Check(settings == (calls == 0 ? requested : confirmed), "runtime receives the full requested or rollback policy");
        if (++calls == 2) return false;
        runtime = settings;
        return true;
    });
    Check(session.HandlePage(PerformanceCommand(requested)).has_value() &&
          Pump([&] { return !session.HasWork(); }) && calls == 2 && runtime == requested &&
          session.PerformanceSettings() == confirmed && HasPerformance(Json(session.State()), confirmed) &&
          HasPerformance(nlohmann::json::parse(file->value.bytes), confirmed) &&
          Json(session.State()).at("error") == "performance-rollback", "page fixture has a real no-effect rollback failure");
    file->fail = false;
    expectMismatch = true;
    const auto saving = session.HandlePage({ApplicationSettingsAction::Language, "en"});
    Check(saving && Json(*saving).at("busy") && Json(*saving).at("error") == "performance-rollback",
          "enqueue cannot temporarily erase an unresolved runtime error");
    Check(Pump([&] { return !session.HasWork(); }) && session.Preferences().language == "en" &&
          Json(session.State()).at("error") == "performance-rollback", "language completion retains runtime mismatch");
    const auto checking = session.HandlePage({ApplicationSettingsAction::CheckUpdate});
    Check(checking && Json(*checking).at("error") == "performance-rollback" &&
          Pump([&] { return transport->entered.load(); }), "checking reply retains runtime mismatch");
    const auto concurrent = session.HandlePage({ApplicationSettingsAction::Language, "zh-CN"});
    Check(concurrent && Json(*concurrent).at("error") == "performance-rollback",
          "busy rejection cannot replace the runtime mismatch");
    transport->release = true;
    Check(Pump([&] { return !session.HasWork(); }) && Json(session.State()).at("update").at("status") == "current" &&
          Json(session.State()).at("error") == "performance-rollback" && calls == 2 && runtime == requested,
          "successful read-only update result cannot clear or repair runtime state");
    transport->throwOnFetch = true;
    Check(session.HandlePage({ApplicationSettingsAction::CheckUpdate}).has_value() &&
          Pump([&] { return !session.HasWork(); }) && Json(session.State()).at("error") == "performance-rollback",
          "an unrelated worker exception cannot mask the unresolved runtime error");
    expectMismatch = false;
    const auto applying = session.HandlePage(PerformanceCommand(confirmed));
    Check(applying && Json(*applying).at("error") == "performance-rollback",
          "performance retry does not claim recovery before the port has completed");
    Check(Pump([&] { return !session.HasWork(); }) && runtime == confirmed && calls == 3 &&
          session.PerformanceSettings() == confirmed && Json(session.State()).at("error") == "",
          "confirmed explicit performance reapply clears the UI error");
}
void VerifyPreferenceSaveOnExit() {
    const auto requested = CustomPerformance("pause");
    Preferences initial;
    initial.performanceSettings.fullscreenBehavior = "ignore";
    for (const auto action : {ApplicationSettingsAction::Language, ApplicationSettingsAction::PerformanceSettings,
                              ApplicationSettingsAction::Autostart, ApplicationSettingsAction::UpdateReminders}) {
        auto file = std::make_shared<File>();
        file->value = {ReadStatus::Loaded, EncodePreferences(initial)};
        auto startup = std::make_shared<Startup>();
        startup->value = EnabledStartupEntry(*StartupCommand(L"C:/Lume/LumeShell.exe"));
        ApplicationSettingsOptions options; options.verification = true;
        options.testPorts = {file, startup, std::make_shared<Transport>(), L"C:/Lume/LumeShell.exe"};
        std::atomic<bool> entered{false}, release{false};
        int notifications = 0;
        ApplicationSettingsSession session(GetModuleHandleW(nullptr), options,
            [&](const std::wstring&) { ++notifications; }, [&](const Performance& settings) {
                Check(settings == requested, "worker applies all performance fields before exit");
                entered = true;
                while (!release) std::this_thread::yield();
                return true;
            });
        const bool performance = action == ApplicationSettingsAction::PerformanceSettings;
        const auto command = performance ? PerformanceCommand(requested) : ApplicationSettingsPageCommand{action, "en", false};
        Check(session.HandlePage(command).has_value(), "setting accepted immediately before exit");
        if (performance)
            Check(Pump([&] { return entered.load(); }), "performance save is deterministically in flight at exit");
        session.Shutdown();
        std::thread finishRuntime([&] { Sleep(20); release = true; });
        session.FlushPreferences();
        finishRuntime.join();
        Check(!session.HasWork(), "accepted preference finishes before its runtime dependency is stopped");
        session.JoinShutdown();
        const auto saved = DecodePreferences(file->value.bytes);
        Check(saved.error.empty() && notifications == 0, "exit save commits without late UI notifications");
        Check(action != ApplicationSettingsAction::Language || saved.preferences.language == "en",
              "language accepted before exit survives restart");
        const auto persisted = nlohmann::json::parse(file->value.bytes);
        const auto& expected = performance ? requested : initial.performanceSettings;
        Check(persisted.at("version") == 6 && HasPerformance(persisted, expected) &&
              saved.preferences.performanceSettings == expected, "complete performance policy survives exit");
        Check(action != ApplicationSettingsAction::Autostart || !saved.preferences.autostart,
              "unchecked autostart accepted before exit survives restart");
        Check(action != ApplicationSettingsAction::UpdateReminders || !saved.preferences.updateReminders,
              "turning off update reminders before exit survives restart");
        ApplicationSettingsSession restored(GetModuleHandleW(nullptr), options, {}, [](const Performance&) { return true; });
        Check(restored.Preferences().language == saved.preferences.language &&
              restored.PerformanceSettings() == saved.preferences.performanceSettings &&
              HasPerformance(Json(restored.State()), expected) &&
              restored.Preferences().autostart == saved.preferences.autostart &&
              restored.Preferences().updateReminders == saved.preferences.updateReminders,
              "new settings session reads all final preferences");
    }
}
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--startup-isolation-only") {
        VerifyDefaultAutostartBoundary();
        std::cout << "application settings startup isolation passed\n";
        return 0;
    }
    VerifyDataDirectoryChoice();
    if (argc == 2 && std::string_view(argv[1]) == "--data-directory-only") {
        std::cout << "application settings data directory session passed\n";
        return 0;
    }
    VerifyPreferenceSaveOnExit();
    VerifyDefaultAutostartBoundary();
    VerifyRuntimeErrorAtPageBoundary();
    auto file = std::make_shared<File>();
    auto startup = std::make_shared<Startup>();
    auto transport = std::make_shared<Transport>();
    ApplicationSettingsOptions options;
    options.verification = true;
    options.testPorts = {file, startup, transport, L"C:\\Lume Native\\LumeShell.exe"};
    startup->value = EnabledStartupEntry(*StartupCommand(options.testPorts.executablePath));
    const auto owner = GetCurrentThreadId();
    std::atomic<int> performanceCalls{0};
    std::atomic<bool> performanceEntered{false}, performanceRelease{true};
    Performance migrated;
    migrated.fullscreenBehavior = "ignore";
    const auto requested = CustomPerformance("pause");
    Performance runtime;
    int notifications = 0;
    std::uint64_t lastRevision = 0;
    ApplicationSettingsSession session(GetModuleHandleW(nullptr), options, [&](const std::wstring& text) {
        Check(GetCurrentThreadId() == owner, "Notify executes only on owning UI thread");
        const auto json = Json(text);
        Check(json.at("revision").get<std::uint64_t>() > lastRevision, "notifications have increasing revisions");
        lastRevision = json.at("revision").get<std::uint64_t>();
        ++notifications;
    }, [&](const Performance& settings) {
        Check(GetCurrentThreadId() != owner, "Restore and performance changes never wait on the UI thread");
        ++performanceCalls; performanceEntered = true;
        while (!performanceRelease) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        runtime = settings;
        return true;
    });
    Check(session.Preferences().language == "en" && !session.BalancedMode() &&
          session.PerformanceSettings() == migrated && HasPerformance(Json(session.State()), migrated) &&
          session.Preferences().autostart && performanceCalls == 0, "构造阶段迁移旧版全屏偏好但不触碰运行时");
    Check(transport->calls == 0 && startup->writes == 0, "construction never checks updates or writes Run");
    Check(startup->reads == 0 && notifications == 0, "constructor only loads the file and never calls UI");
    Check(session.Restore(), "restore queues independent worker");
    Check(Pump([&] { return !session.HasWork(); }) && performanceCalls == 1 && runtime == migrated &&
          startup->reads > 0 && session.Preferences().autostart && startup->writes == 0 && transport->calls == 0,
          "restore reads real Run state and applies migrated preferences without any registration or network writes");

    lume::ui::ApplicationSettingsPageCommand scale;
    scale.action=ApplicationSettingsAction::InterfaceScale;scale.scalePercent=50;
    Check(session.HandlePage(scale).has_value()&&Pump([&]{return !session.HasWork();})&&
          session.Preferences().interfaceScale==50&&DecodePreferences(file->value.bytes).preferences.interfaceScale==50,
          "interface scale reaches the settings worker and persists independently of wallpaper policy");
    const auto upgraded = nlohmann::json::parse(file->value.bytes);
    Check(upgraded.at("version") == 6 && HasPerformance(upgraded, migrated),
          "first save migrates the old fullscreen intent without writing the legacy switch");
    file->fail=true;scale.scalePercent=75;
    Check(session.HandlePage(scale).has_value()&&Pump([&]{return !session.HasWork();})&&
          session.Preferences().interfaceScale==50,"scale save failure publishes the old confirmed scale for window rollback");
    file->fail=false;scale.scalePercent=75;
    Check(session.HandlePage(scale).has_value()&&Pump([&]{return !session.HasWork();})&&
          session.Preferences().interfaceScale==75,"scale can restore the original layout");
    performanceEntered = false; performanceRelease = false;
    const auto start = GetTickCount64();
    Check(session.HandlePage(PerformanceCommand(requested)).has_value(), "performance action accepted");
    Check(GetTickCount64() - start < 100, "UI does not wait on a slow wallpaper port");
    Check(Pump([&] { return performanceEntered.load(); }), "worker reaches runtime port");
    Check(Json(session.State()).at("busy") && session.PerformanceSettings() == migrated &&
          HasPerformance(Json(session.State()), migrated), "pending change preserves confirmed snapshot");
    Check(session.HandlePage({ApplicationSettingsAction::Language, "zh-CN"}).has_value() &&
          session.Preferences().language == "en", "concurrent mutation cannot overtake in-flight performance transaction");
    performanceRelease = true;
    Check(Pump([&] { return !session.HasWork(); }) && performanceCalls == 2 && runtime == requested &&
          session.PerformanceSettings() == requested && HasPerformance(Json(session.State()), requested) &&
          DecodePreferences(file->value.bytes).preferences.performanceSettings == requested,
          "worker completion publishes and persists the confirmed performance settings");

    Check(session.HandlePage({ApplicationSettingsAction::CheckUpdate}).has_value(), "manual update check accepted");
    Check(Pump([&] { return transport->entered.load(); }), "manual check executes asynchronously");
    Check(session.HandlePage({ApplicationSettingsAction::CheckUpdate}).has_value() && transport->calls == 1,
          "concurrent manual checks coalesce without duplicate requests");
    transport->release = true;
    Check(Pump([&] { return !session.HasWork(); }) &&
          Json(session.State()).at("update").at("status") == "incompatible", "old Electron release is never downloadable");
    Check(session.HandlePage({ApplicationSettingsAction::DownloadUpdate}).has_value(), "download action is explicitly rejected by backend");
    Check(Pump([&] { return !session.HasWork(); }) && transport->calls == 1 &&
          Json(session.State()).at("update").at("status") == "incompatible", "no download network request for incompatible source");
    Check(session.HandlePage({ApplicationSettingsAction::InstallUpdate}).has_value(), "install action handled without execution");
    Check(Pump([&] { return !session.HasWork(); }) &&
          Json(session.State()).at("update").at("status") == "incompatible", "never pretend an installation started");
    transport->offline = true;
    Check(session.HandlePage({ApplicationSettingsAction::CheckUpdate}).has_value(), "offline retry accepted");
    Check(Pump([&] { return !session.HasWork(); }) &&
          Json(session.State()).at("error") == "update-offline", "offline error reaches UI truthfully");
    transport->entered = false; transport->release = false;
    Check(session.HandlePage({ApplicationSettingsAction::CheckUpdate}).has_value(), "start a cancellable request");
    Check(Pump([&] { return transport->entered.load(); }), "request entered before shutdown");
    const auto count = notifications;
    const auto shutdownStart = GetTickCount64();
    session.Shutdown();
    Check(GetTickCount64() - shutdownStart < 100, "shutdown does not wait for network");
    Check(Pump([&] { return !session.HasWork(); }) && transport->exited && notifications == count,
          "shutdown cancels worker and discards stale notifications");
    Check(!Json(session.State()).at("busy").get<bool>(), "cancelled snapshot stops reporting busy when the worker really exits");
    Check(!session.HandlePage({ApplicationSettingsAction::Autostart, {}, true}), "stopped session refuses mutations");
    session.Shutdown();
    session.JoinShutdown();
    session.JoinShutdown();
    Check(!session.HasWork(), "joined worker has really stopped");

    std::atomic<bool> portEntered{false}, actorStopped{false};
    std::atomic<int> portCalls{0};
    int lateNotifications = 0;
    ApplicationSettingsSession stopping(GetModuleHandleW(nullptr), options,
        [&](const std::wstring&) { ++lateNotifications; }, [&](const Performance& settings) {
            Check(settings == requested, "restore reads every persisted performance setting");
            ++portCalls;
            portEntered = true;
            while (!actorStopped) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return false;
        });
    Check(stopping.Restore() && Pump([&] { return portEntered.load(); }), "restore port blocks only its own worker");
    const auto beforeCancel = lateNotifications;
    const auto cancelStart = GetTickCount64();
    stopping.Shutdown();
    Check(GetTickCount64() - cancelStart < 100 && stopping.HasWork(),
          "cancel does not hide or detach a still-executing wallpaper port");
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    Check(stopping.HasWork(), "HasWork stays true throughout an outstanding runtime call");
    actorStopped = true;
    stopping.JoinShutdown();
    Check(!stopping.HasWork() && portCalls == 1 && lateNotifications == beforeCancel,
          "cancel actor then join stops every dependency call before wallpaper destruction");
    transport->entered = false;
    transport->exited = false;
    transport->release = false;
    {
        ApplicationSettingsSession destruction(GetModuleHandleW(nullptr), options, {}, [](bool) { return true; });
        Check(destruction.HandlePage({ApplicationSettingsAction::CheckUpdate}).has_value() &&
              Pump([&] { return transport->entered.load(); }), "destructor cancellation fixture entered fetch");
    }
    Check(transport->exited, "destruction joins a cancellable fetch without needing a UI message pump");
    std::cout << "application settings session passed\n";
}
