#include "apps/settings-shell/material/material_settings.h"
#include "apps/settings-shell/material/material_page.h"
#include "apps/settings-shell/ui/guide_modules.h"
#include "apps/shell/glass_settings_codec.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using lume::remake::MaterialKind;
using lume::remake::MaterialGroup;
using lume::remake::MaterialSettings;

void Check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

std::string ReadFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    Check(input.good(), "open committed material profile");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void CornerScenario(const fs::path& root) {
    namespace corners = lume::platform::windows::widget_corner;
    namespace scope = lume::platform::windows::glass_scope;
    constexpr float Natural = 34.f;
    const auto file = root / "corners.json";
    const auto path = file.u8string();
    MaterialSettings settings;
    Check(settings.Initialize(path) && !fs::exists(file) &&
          settings.CornerRadius(scope::Dock, Natural) == Natural &&
          corners::Resolve(scope::Dock, Natural) == Natural,
          "an unspecified Dock corner preserves its natural 34 DIP radius without creating a profile");
    auto profile = settings.Values();
    profile.glareAngle = -37.5f;
    profile.frostBlur = 43;
    Check(settings.Save(profile), "save a material profile before adding corner overrides");

    MaterialSettings reopened;
    Check(reopened.Initialize(path) && reopened.CornerRadius(scope::Dock, Natural) == Natural &&
          corners::Resolve(scope::Dock, Natural) == Natural,
          "a profile without corner choices keeps the existing natural Dock shape");
    Check(reopened.SaveCornerRadius(scope::Dock, 12.5f) &&
          reopened.SaveCornerRadius(scope::Calendar, 7.f) &&
          reopened.CornerRadius(scope::Dock, Natural) == 12.5f &&
          reopened.CornerRadius(scope::Calendar, Natural) == 7.f &&
          corners::Resolve(scope::Dock, Natural) == 12.5f &&
          corners::Resolve(scope::Calendar, Natural) == 7.f &&
          reopened.Values().glareAngle == -37.5f && reopened.Values().frostBlur == 43,
          "corner choices publish immediately for each component and preserve material values");
    MaterialSettings restarted;
    Check(restarted.Initialize(path) && restarted.CornerRadius(scope::Dock, Natural) == 12.5f &&
          restarted.CornerRadius(scope::Calendar, Natural) == 7.f &&
          corners::Resolve(scope::Dock, Natural) == 12.5f &&
          corners::Resolve(scope::Calendar, Natural) == 7.f &&
          restarted.Values().glareAngle == -37.5f && restarted.Values().frostBlur == 43,
          "restart restores independent corner choices and the global material profile together");
    Check(restarted.SaveCornerRadius(scope::Dock, 0.f) &&
          restarted.CornerRadius(scope::Dock, Natural) == 0.f &&
          corners::Resolve(scope::Dock, Natural) == 0.f &&
          restarted.Initialize(path) && restarted.CornerRadius(scope::Dock, Natural) == 0.f &&
          corners::Resolve(scope::Dock, Natural) == 0.f,
          "zero is a persisted square corner choice");
    Check(restarted.SaveCornerRadius(scope::Dock, 48.f) &&
          restarted.Initialize(path) && restarted.CornerRadius(scope::Dock, Natural) == 48.f &&
          corners::Resolve(scope::Dock, Natural) == 48.f,
          "48 DIP endpoint survives restart and reaches the corner renderer");

    const auto second = scope::ForInstance(scope::Moments, 1);
    const auto lastList = scope::ForInstance(scope::TodayTodo, 31);
    Check(restarted.SaveCornerRadius(second, 9.f) && restarted.SaveCornerRadius(lastList, 14.f) &&
          restarted.Initialize(path) && corners::Resolve(second, Natural) == 9.f &&
          corners::Resolve(lastList, Natural) == 14.f && corners::Resolve(scope::Moments, Natural) == Natural &&
          restarted.SaveCornerRadius(second, std::nullopt) && restarted.Initialize(path) &&
          corners::Resolve(second, Natural) == Natural && corners::Resolve(lastList, Natural) == 14.f,
          "extra Moments and checklist windows persist and reset their own corners independently");
    const auto committed = ReadFile(file);
    for (const float invalid : {-1.f, 49.f, std::numeric_limits<float>::infinity(),
                                std::numeric_limits<float>::quiet_NaN()}) {
        Check(!restarted.SaveCornerRadius(scope::Dock, invalid) &&
              restarted.CornerRadius(scope::Dock, Natural) == 48.f &&
              corners::Resolve(scope::Dock, Natural) == 48.f && ReadFile(file) == committed,
              "out-of-range or non-finite radius preserves the committed file, snapshot and runtime");
    }
    HANDLE lock = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(lock != INVALID_HANDLE_VALUE, "lock corner profile destination");
    const bool saved = restarted.SaveCornerRadius(scope::Dock, 16.f);
    const bool cleared = restarted.SaveCornerRadius(scope::Dock, std::nullopt);
    CloseHandle(lock);
    Check(!saved && !cleared && restarted.CornerRadius(scope::Dock, Natural) == 48.f &&
          corners::Resolve(scope::Dock, Natural) == 48.f &&
          restarted.CornerRadius(scope::Calendar, Natural) == 7.f &&
          ReadFile(file) == committed && !fs::exists(root / "corners.json.tmp"),
          "failed replacement and clear preserve live corners, committed snapshot and file without a temporary leak");
    Check(restarted.Reset(MaterialKind::Liquid) &&
          restarted.Values().glareAngle == LumeStudioSettingsDefaults.glareAngle &&
          restarted.Values().frostBlur == 43 &&
          restarted.CornerRadius(scope::Dock, Natural) == 48.f &&
          restarted.CornerRadius(scope::Calendar, Natural) == 7.f &&
          corners::Resolve(scope::Dock, Natural) == 48.f,
          "resetting liquid material leaves component corner choices intact");
    Check(restarted.Reset(MaterialKind::Frosted) &&
          restarted.Values().frostBlur == LumeStudioSettingsDefaults.frostBlur &&
          restarted.Initialize(path) && restarted.CornerRadius(scope::Dock, Natural) == 48.f &&
          restarted.CornerRadius(scope::Calendar, Natural) == 7.f &&
          corners::Resolve(scope::Dock, Natural) == 48.f,
          "resetting frosted material preserves persisted corners through restart");
    Check(restarted.SaveCornerRadius(scope::Dock, std::nullopt) &&
          restarted.CornerRadius(scope::Dock, Natural) == Natural &&
          corners::Resolve(scope::Dock, Natural) == Natural &&
          restarted.CornerRadius(scope::Calendar, Natural) == 7.f &&
          restarted.Initialize(path) && restarted.CornerRadius(scope::Dock, Natural) == Natural &&
          corners::Resolve(scope::Dock, Natural) == Natural &&
          restarted.CornerRadius(scope::Calendar, Natural) == 7.f,
          "clearing the Dock override restores natural 34 DIP after restart and preserves other component choices");
    Check(restarted.SaveCornerRadius(scope::Calendar, std::nullopt) &&
          corners::Resolve(scope::Calendar, Natural) == Natural &&
          !GetModuleHandleW(L"LumeGlass.dll"), "corner settings alone do not load the renderer");
}

void GroupScenario(const fs::path& root) {
    namespace codec = lume::shell::glass_codec;
    namespace scope = lume::platform::windows::glass_scope;
    const auto file = root / "groups.json";
    MaterialSettings settings;
    Check(settings.Initialize(file.u8string()) && settings.SaveCornerRadius(scope::Dock, 13.f),
          "create isolated group reset profile with a corner override");
    auto defaults = codec::Encode(LumeStudioSettingsDefaults);
    defaults["blurRadius"] = 1.f;
    auto edited = LumeStudioSettingsDefaults;
    for (const auto& field : codec::Fields) edited.*field.member = 3.f;
    edited.refDistance = .148f;
    edited.tintAlpha = .8f;
    edited.blurEdge = 0;
    auto original = codec::Encode(edited);
    original["blurEdge"] = true;
    for (auto group : {MaterialGroup::Glass, MaterialGroup::Lighting, MaterialGroup::Reflection,
                       MaterialGroup::DarkEdge, MaterialGroup::Shadow, MaterialGroup::Frosted}) {
        Check(settings.Save(edited), "customize every liquid and frosted setting");
        // The persisted schema groups fields by name; check all other values too.
        auto expected = original;
        for (const auto& entry : defaults.items()) {
            const auto& key = entry.key();
            const auto section = key.find("glare") == 0 ? MaterialGroup::Lighting :
                key.find("fresnel") == 0 ? MaterialGroup::Reflection :
                key.find("darkEdge") == 0 ? MaterialGroup::DarkEdge :
                key.find("shadow") == 0 ? MaterialGroup::Shadow :
                key.find("frost") == 0 ? MaterialGroup::Frosted : MaterialGroup::Glass;
            if (section == group) expected[key] = entry.value();
        }
        settings.Preview(LumeStudioSettingsDefaults);
        Check(settings.ResetGroup(group) && codec::Encode(settings.Values()) == expected,
              "reset only the selected material section, ignoring uncommitted slider previews");
        Check(settings.Initialize(file.u8string()) && codec::Encode(settings.Values()) == expected &&
              settings.CornerRadius(scope::Dock, 34.f) == 13.f,
              "section reset persists without changing other sections or component corners");
    }
    const auto committed = ReadFile(file);
    HANDLE lock = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(lock != INVALID_HANDLE_VALUE, "lock group profile");
    settings.Preview(LumeStudioSettingsDefaults);
    const bool reset = settings.ResetGroup(MaterialGroup::Lighting);
    CloseHandle(lock);
    Check(!reset && settings.Values().glareFactor == edited.glareFactor && ReadFile(file) == committed &&
          !fs::exists(root / "groups.json.tmp"), "failed group reset preserves committed settings");
    Check(settings.SaveCornerRadius(scope::Dock, std::nullopt), "release isolated corner override");
}


void LegacyFixedBlurScenario(const fs::path& root) {
    namespace codec = lume::shell::glass_codec;
    const auto file = root / "legacy-blur-off.json";
    auto saved = LumeStudioSettingsDefaults;
    saved.blurEdge = 0;
    saved.blurRadius = 1.f;
    saved.refDistance = .117f;
    saved.refDispersion = 9.23f;
    saved.tintRed = 31;
    saved.tintGreen = 97;
    saved.tintBlue = 213;
    saved.tintAlpha = .34f;
    const auto original = codec::Json{{"version", 1}, {"profile", codec::Encode(saved)}}.dump(2);
    std::ofstream(file, std::ios::binary) << original;
    MaterialSettings settings;
    auto effective = saved;
    effective.blurEdge = 1;
    Check(settings.Initialize(file.u8string()) && settings.Values().blurEdge == 1 &&
          codec::Encode(settings.Values()) == codec::Encode(effective) && ReadFile(file) == original,
          "loading an old blur-off profile enables edge blur in memory and preserves every other value and original byte");

    auto preview = saved;
    preview.refThickness = 36.5f;
    settings.Preview(preview);
    Check(codec::Encode(settings.Values()) == codec::Encode(effective) && ReadFile(file) == original,
          "a blur-off preview leaves the committed effective snapshot and legacy file unchanged");
    settings.CancelPreview();
    Check(codec::Encode(settings.Values()) == codec::Encode(effective) && ReadFile(file) == original,
          "cancelling a legacy preview preserves its enabled committed snapshot without rewriting the file");

    Check(settings.Save(preview), "save a caller profile that still requests disabled edge blur");
    auto expected = preview;
    expected.blurEdge = 1;
    const auto persisted = codec::Json::parse(ReadFile(file));
    Check(codec::Encode(settings.Values()) == codec::Encode(expected) &&
          persisted["profile"]["blurEdge"] == true &&
          persisted["profile"] == codec::Encode(expected),
          "saving normalizes edge blur while retaining hidden tint and all other requested controls");
    MaterialSettings restarted;
    Check(restarted.Initialize(file.u8string()) &&
          codec::Encode(restarted.Values()) == codec::Encode(expected),
          "the enabled edge blur and preserved legacy tint survive a fresh settings instance");
    Check(!GetModuleHandleW(L"LumeGlass.dll"), "legacy profile normalization never loads the material DLL");
}

void LiquidPageScenario(const fs::path& root) {
    namespace codec = lume::shell::glass_codec;
    using lume::remake::MaterialPage;
    using lume::remake::PageBounds;
    using S = LumeStudioSettings;
    struct NumericControl {
        std::size_t group, row;
        float S::*field;
        float minimum, step;
    };
    const NumericControl controls[] = {
        {1, 0, &S::refThickness, 1.f, .01f},
        {1, 1, &S::refDistance, 0.f, .001f},
        {1, 2, &S::refFactor, 1.f, .01f},
        {1, 3, &S::refDispersion, 0.f, .01f},
        {1, 4, &S::blurRadius, 1.f, 1.f},
        {2, 0, &S::glareAngle, -180.f, .01f},
        {2, 1, &S::glareFactor, 0.f, .01f},
        {2, 2, &S::glareRange, 0.f, .01f},
        {2, 3, &S::glareHardness, 0.f, .01f},
        {2, 4, &S::glareConvergence, 0.f, .01f},
        {2, 5, &S::glareOppositeFactor, 0.f, .01f},
        {3, 0, &S::fresnelFactor, 0.f, .01f},
        {3, 1, &S::fresnelRange, 0.f, .01f},
        {3, 2, &S::fresnelHardness, 0.f, .01f},
        {4, 0, &S::darkEdgeFactor, 0.f, 1.f},
        {4, 1, &S::darkEdgeWidth, 0.f, .1f},
        {4, 2, &S::darkEdgeRange, 0.f, 1.f},
        {4, 3, &S::darkEdgeFade, 0.f, 1.f},
        {4, 4, &S::darkEdgeSoftness, 0.f, .1f},
        {4, 5, &S::darkEdgeLighting, 0.f, 1.f},
        {5, 0, &S::shadowFactor, 0.f, .01f},
        {5, 1, &S::shadowExpand, 2.f, .01f},
        {5, 2, &S::shadowX, -20.f, .1f},
        {5, 3, &S::shadowY, -20.f, .1f},
    };
    for (const char* language : {"zh-CN", "zh-TW", "en"}) {
        const auto file = root / (std::string("page-") + language + ".json");
        MaterialSettings settings;
        Check(settings.Initialize(file.u8string()), "initialize an isolated material page profile");
        auto saved = settings.Values();
        saved.tintRed = 31;
        saved.tintGreen = 97;
        saved.tintBlue = 213;
        saved.tintAlpha = .34f;
        saved.blurEdge = 0;
        Check(settings.Save(saved), "prepare legacy tint values behind the simplified page");
        lume::platform::windows::MenuStyleSettings menuStyle;
        Check(menuStyle.Initialize((root / "menu-style.json").u8string()),
              "initialize an isolated context-menu style profile");
        MaterialPage page(settings, menuStyle);
        page.Refresh(language);
        PageBounds bounds{252, 720, 620, 0};
        const std::size_t groupRows[] = {2, 5, 6, 3, 6, 4};
        for (std::size_t group = 0; group < 6; ++group) {
            const auto last = page.GuideTarget(bounds, {group, groupRows[group] - 1, 1});
            const auto absent = page.GuideTarget(bounds, {group, groupRows[group], 1});
            Check(last.bottom > last.top && absent.bottom == absent.top,
                  "each language exposes the expected material rows without tint, tint-strength or edge-blur controls");
        }
        for (const auto& step : lume::remake::guide::Materials) {
            const auto target = page.GuideTarget(bounds, step.anchor);
            Check(target.right > target.left && target.bottom > target.top,
                  "each real material guide anchor resolves on the simplified liquid page in all three languages");
        }
        const auto blurGuide = page.GuideTarget(bounds, lume::remake::guide::Materials[2].anchor);
        const auto blurRow = page.GuideTarget(bounds, {controls[4].group, controls[4].row, 1});
        Check(blurGuide.left == blurRow.left && blurGuide.top == blurRow.top &&
              blurGuide.right == blurRow.right && blurGuide.bottom == blurRow.bottom,
              "the final material guide step targets the retained liquid blur-radius row");
        // Down traverses rows only, so no popup, colour chooser or HWND is needed.
        Check(page.Key(nullptr, bounds, VK_DOWN, bounds.scroll) &&
              page.Key(nullptr, bounds, VK_DOWN, bounds.scroll),
              "reach the retained material selector and reset action without opening either");
        for (const auto& control : controls) {
            Check(page.Key(nullptr, bounds, VK_DOWN, bounds.scroll), "focus a remaining numeric material control");
            const auto row = page.GuideTarget(bounds, {control.group, control.row, 1});
            Check(row.bottom > row.top && row.top >= 52.f && row.bottom <= bounds.height,
                  "keyboard navigation keeps each retained numeric control in the visible page bounds");
            auto expected = settings.Values();
            expected.*control.field = control.minimum + control.step;
            Check(page.Key(nullptr, bounds, VK_HOME, bounds.scroll) &&
                  page.Key(nullptr, bounds, VK_RIGHT, bounds.scroll) &&
                  codec::Encode(settings.Values()) == codec::Encode(expected) &&
                  settings.Values().blurEdge == 1 && !*page.Error().For(language),
                  "every remaining numeric control commits only its own value in all three languages");
        }
        Check(settings.Values().tintRed == 31 && settings.Values().tintGreen == 97 &&
              settings.Values().tintBlue == 213 && settings.Values().tintAlpha == .34f,
              "the simplified page preserves previously saved hidden tint values");
    }
    Check(!GetModuleHandleW(L"LumeGlass.dll"), "page keyboard coverage never loads the material renderer");
}

void Scenario(const fs::path& root) {
    const auto file = root / "materials.json";
    const auto path = file.u8string();
    const auto& defaults = LumeStudioSettingsDefaults;
    MaterialSettings settings;
    Check(settings.Initialize(path) && !fs::exists(file) && settings.Values().blurRadius == 1.f && settings.Values().blurEdge,
          "first run uses minimum radius 1 without writing a profile");
    const auto partial = root / "partial.json";
    std::ofstream(partial) << R"({"version":1,"profile":{"glareAngle":45}})";
    MaterialSettings legacy;
    Check(legacy.Initialize(partial.u8string()) && legacy.Values().blurRadius == 1.f && legacy.Values().glareAngle == 45.f,
          "missing radius uses the remake default without replacing saved values");
    const auto savedRadius = root / "saved-radius.json";
    const std::string oldProfile = R"({"version":1,"profile":{"blurRadius":50,"glareAngle":45}})";
    std::ofstream(savedRadius) << oldProfile;
    Check(legacy.Initialize(savedRadius.u8string()) && legacy.Values().blurRadius == 50.f &&
          legacy.Values().glareAngle == 45.f && ReadFile(savedRadius) == oldProfile,
          "a saved radius 50 remains unchanged when loading the new default");
    Check(settings.Initialize(path), "return to the first-run profile");
    auto edited = settings.Values();
    edited.blurRadius = 37.f;
    edited.refDistance = .117f;
    edited.tintBlue = 17;
    edited.blurEdge = 0;
    edited.glareAngle = -52.25f;
    edited.fresnelRange = 21.5f;
    edited.darkEdgeWidth = 3.5f;
    edited.shadowY = 8;
    edited.frostTint = 16;
    edited.frostBlur = 35;
    edited.frostBrightness = 91;
    settings.Preview(edited);
    Check(!fs::exists(file) && settings.Values().glareAngle == defaults.glareAngle, "preview is transient");
    settings.CancelPreview();
    Check(settings.Save(edited), "save global profile");

    MaterialSettings reopened;
    Check(reopened.Initialize(path), "read profile from disk");
    const auto& value = reopened.Values();
    Check(value.blurRadius == 37.f && value.refDistance == .117f && value.tintBlue == 17 && value.blurEdge && value.glareAngle == -52.25f &&
          value.fresnelRange == 21.5f && value.darkEdgeWidth == 3.5f && value.shadowY == 8 &&
          value.frostTint == 16 && value.frostBlur == 35 && value.frostBrightness == 91, "restore both materials");
    Check(reopened.Reset(MaterialKind::Liquid) && value.blurRadius == 1.f && value.refDistance == defaults.refDistance &&
          value.glareAngle == defaults.glareAngle && value.blurEdge == defaults.blurEdge &&
          value.frostTint == 16 && value.frostBlur == 35 && value.frostBrightness == 91, "reset only liquid");
    Check(reopened.Save(edited) && reopened.Reset(MaterialKind::Frosted) && value.blurRadius == 37.f && value.shadowY == 8 &&
          value.blurEdge && value.glareAngle == -52.25f && value.frostTint == defaults.frostTint &&
          value.frostBlur == defaults.frostBlur && value.frostBrightness == defaults.frostBrightness,
          "reset only frosted");

    // Keep the destination readable, but deny the atomic replacement.
    HANDLE lock = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(lock != INVALID_HANDLE_VALUE, "lock destination");
    reopened.Preview(edited);
    const bool saved = reopened.Save(edited);
    CloseHandle(lock);
    Check(!saved && value.frostBlur == defaults.frostBlur && !fs::exists(root / "materials.json.tmp"),
          "failed replacement cancels preview and preserves snapshot");
    Check(reopened.Initialize(path) && value.frostBlur == defaults.frostBlur && value.refDistance == .117f,
          "failed replacement preserves file");
    edited.frostBlur = 120;
    edited.refThickness = -10;
    Check(reopened.Save(edited) && reopened.Initialize(path) && value.frostBlur == 100 && value.refThickness == 1,
          "retry after failure clamps to shader bounds");

    const auto broken = root / "broken.json";
    std::ofstream(broken) << "{";
    Check(!reopened.Initialize(broken.u8string()) && value.refDistance == defaults.refDistance &&
          !reopened.Save(edited) && fs::file_size(broken) == 1, "unreadable profile is not overwritten");
    Check(!reopened.Initialize("relative.json") && !reopened.Save(edited), "reject a working directory path");
    Check(!GetModuleHandleW(L"LumeGlass.dll"), "settings alone do not load the renderer");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const auto root = std::filesystem::absolute(argv[1]) /
            ("materials-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        Check(std::filesystem::create_directories(root), "create isolated profile directory");
        Scenario(root);
        CornerScenario(root);
        GroupScenario(root);
        LegacyFixedBlurScenario(root);
        LiquidPageScenario(root);
        std::cout << "Global materials, fixed edge blur, simplified three-language page and component corners passed\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
