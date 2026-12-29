#include "core/application_settings/application_settings.h"
#include <cstdlib>
#include <iostream>
#include <string>
using namespace lume::application_settings;
namespace {
void Check(bool ok, const char* reason) {
    if (!ok) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}

std::string SettingsShellManifest(const std::string& version) {
    return R"({"version":")" + version +
        R"(","channel":"native-verification","runtime":"native-win32","implementation":"settings-shell","downloadUrl":"https://static.lumedesktop.com/releases/LumeSetup-)" +
        version + R"(.exe?cache=1","sha256":")" + std::string(64, 'B') + R"(","size":12345})";
}

void CheckSettingsShellUpdates() {
    const auto firstRelease = SettingsShellManifest("1.2.0");
    for (const auto* older : {"1.1.7", "1.1.8"}) {
        const auto release = EvaluateManifest(firstRelease, older);
        Check(release.update.status == "available" && release.error.empty() &&
              release.update.version == "1.2.0" && release.installer.size == 12345 &&
              release.installer.url == "https://static.lumedesktop.com/releases/LumeSetup-1.2.0.exe?cache=1",
              "older official clients accept the first settings-shell release and its additional identity field");
    }
    constexpr auto installed = "1.2.0";
    const std::string url = "https://static.lumedesktop.com/releases/LumeSetup-1.2.1.exe?cache=1";
    const std::string hash(64, 'B');
    const std::string body = SettingsShellManifest("1.2.1");
    const auto update = EvaluateRemakeManifest(body, installed);
    Check(update.update.status == "available" && update.update.version == "1.2.1" && update.error.empty() &&
          update.installer.url == url && update.installer.sha256 == hash && update.installer.size == 12345,
          "settings-shell 1.2.0 exposes the complete validated 1.2.1 descriptor");
    for (const auto* current : {"1.2.1.0", "1.2.2"}) {
        const auto result = EvaluateRemakeManifest(body, current);
        Check(result.update.status == "current" && result.installer.url.empty(), "settings-shell cannot reinstall or downgrade");
    }
    Check(EvaluateRemakeManifest(
        R"({"version":"1.1.8","runtime":"native-win32","channel":"native-verification"})", installed).update.status == "current",
        "historical official manifests without settings-shell identity do not become false update errors");
    const auto reject = [&](const std::string& field, const std::string& replacement, const char* status) {
        auto invalid = body;
        invalid.replace(invalid.find(field), field.size(), replacement);
        const auto result = EvaluateRemakeManifest(invalid, installed);
        Check(result.update.status == status && !result.error.empty() && result.installer.url.empty() &&
              result.installer.sha256.empty() && !result.installer.size, "rejected settings-shell manifest leaked a download");
    };
    reject("native-verification", "remake", "incompatible");
    reject("native-verification", "stable", "incompatible");
    reject("native-win32", "electron", "incompatible");
    reject(R"(,"implementation":"settings-shell")", "", "incompatible");
    reject(R"("implementation":"settings-shell")", R"("implementation":"original-shell")", "incompatible");
    reject(R"("implementation":"settings-shell")", R"("implementation":null)", "incompatible");
    reject(R"("implementation":"settings-shell")", R"("implementation":["settings-shell"])", "incompatible");
    reject("LumeSetup-", "LumedesktopSetup-", "incompatible");
    reject("1.2.1.exe", "1.2.1-UpdateTest.exe", "incompatible");
    reject("1.2.1.exe", "1.2.2.exe", "incompatible");
    reject(url, "https://lumedesktop.com/LumedesktopSetup-1.2.1.exe?file=/LumeSetup-1.2.1.exe", "incompatible");
    reject("https://", "http://", "error");
    reject("static.lumedesktop.com", "static.lumedesktop.com.example.org", "error");
    reject(hash, std::string(64, 'z'), "error");
    reject(hash, std::string(63, 'B'), "error");
    reject("12345", "1073741825", "error");
    reject("12345", "1.5", "error");
    reject(R"(,"size":12345)", "", "error");
}
}
int main() {
    Check(std::string(CurrentVersion) == "1.2.0", "new workspace identifies the 1.2.0 release");
    Check(CompareVersions(CurrentVersion,"1.0.3.3")==1,"1.2.0 supersedes four-segment 1.0.3.3");
    Check(CompareVersions("1.0.3.2", "1.0.2.1") == 1, "release is newer than the accepted baseline");
    Check(CompareVersions("1.0.3.2", "1.0.3") == 1, "fourth version segment identifies the patch release");
    Check(CompareVersions("1.0.2.2", "1.0.2.1") == 1, "compare the fourth version segment");
    Check(CompareVersions("1.0.2", "1.0.2.1") == -1, "missing fourth segment is zero");
    Check(CompareVersions("1.0", "1.0.0.0") == 0, "zero padding is numerically equivalent");
    Check(CompareVersions("1.10.0", "1.9.99") == 1, "numeric not lexical version comparison");
    for (const auto* bad : {"", "1", "1.", "1..2", "1.2.3.4.5", "1.2-beta", "-1.2", " 1.2", "1.2e2", "999999999999999999999.0"})
        Check(!CompareVersions(bad, CurrentVersion), "reject malformed or overflowing versions");
    Check(EvaluateManifest(R"({"version":"1.2.0"})").update.status == "current", "current native version does not require an installer");
    Check(EvaluateManifest(R"({"version":"1.0.2.1"})").update.status == "current", "accepted previous native version does not require an installer");
    Check(EvaluateManifest(R"({"version":"1.0.1","downloads":{}})").update.status == "current",
          "older official Electron manifest is current, without requiring irrelevant native download fields");
    // Use a fixed older install so these cases reach identity checks after a release bump.
    constexpr auto olderInstall = "1.0.7";
    Check(EvaluateManifest(R"({"version":"1.2.0","downloadUrl":"https://lumedesktop.com/old-electron.exe"})", olderInstall).update.status == "incompatible",
          "new Electron package without explicit native identity is blocked");
    Check(EvaluateManifest(R"({"version":"1.2.0","runtime":"electron","channel":"native-verification"})", olderInstall).update.status == "incompatible",
          "wrong runtime blocked");
    Check(EvaluateManifest(R"({"version":"1.2.0","runtime":"native-win32","channel":"stable"})", olderInstall).update.status == "incompatible",
          "wrong native channel blocked");
    for (const auto* body : {
        R"({"version":"1.2.0","runtime":null,"channel":"native-verification"})",
        R"({"version":"1.2.0","runtime":["native-win32"],"channel":"native-verification"})",
        R"({"version":"1.2.0","runtime":"native-win32","channel":1})"
    }) Check(EvaluateManifest(body, olderInstall).update.status == "incompatible", "new version requires explicit string identity, never a coerced one");
    const std::string valid = R"({"version":"1.2.0","runtime":"native-win32","channel":"native-verification","downloadUrl":"https://www.lumedesktop.com/LumeSetup-1.2.0.exe","sha256":")" +
        std::string(64, 'a') + R"(","size":1024})";
    const auto release = EvaluateManifest(valid, olderInstall);
    Check(release.update.status == "available" && release.update.version == "1.2.0" && release.error.empty() && release.installer.size == 1024,
          "valid native metadata exposes a verified download descriptor");
    for (const auto* bad : {"https://lumedesktop.com.evil.test/x.exe", "http://lumedesktop.com/x.exe",
                            "https://user@lumedesktop.com/x.exe", "https://lumedesktop.com:443/x.exe",
                            "https://lumedesktop.com\\evil/x.exe", "https://lumedesktop.com/x.exe#fragment"})
        Check(!IsOfficialUpdateUrl(bad), "strict official URL policy");
    for (const auto* bad : {
        R"({"version":"1.2.0","version":"1.0.2.1"})", R"({"version":123})", "{", "[]",
        R"({"version":"1.2.0","runtime":"native-win32","channel":"native-verification"})"
    }) Check(EvaluateManifest(bad, olderInstall).update.status == "error", "invalid native metadata is not current or downloadable");
    const auto sizeField = valid.find("\"size\":1024");
    for (const auto* size : {"true", "1", "1073741825", "1.0", "\"1024\""}) {
        auto invalidSize = valid;
        invalidSize.replace(sizeField, std::string("\"size\":1024").size(), std::string("\"size\":") + size);
        Check(EvaluateManifest(invalidSize, olderInstall).update.status == "error", "installer metadata has strictly bounded integer size");
    }
    Check(EvaluateManifest(std::string(65537, ' ')).update.status == "error", "bounded manifest");
    CheckSettingsShellUpdates();
    std::cout << "application settings update policy passed\n";
}
