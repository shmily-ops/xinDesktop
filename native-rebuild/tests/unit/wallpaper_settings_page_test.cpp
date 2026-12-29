#include "apps/settings-shell/wallpaper/wallpaper_controller.h"
#include "apps/settings-shell/wallpaper/wallpaper_settings_page.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace lume::remake;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Render a real pair of gallery covers through the full 125% shrink. A change of
// decode key would replace a previously painted image with a uniform placeholder.
void CheckCoverTransition(HWND hwnd, const fs::path& root, const fs::path& assets) {
    namespace win = lume::platform::windows;
    WallpaperController library;
    Check(library.Initialize(GetModuleHandleW(nullptr),nullptr,root.u8string(),{}), "isolated library");
    Check(library.Open(true), "open local library");
    const auto wait = [](auto ready) {
        const auto until = GetTickCount64()+5000;
        while (!ready()) {
            Check(GetTickCount64() < until, "timed out waiting for local covers");
            MsgWaitForMultipleObjects(0,nullptr,FALSE,10,QS_ALLINPUT);
            MSG message{};
            while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&message);
        }
    };
    const auto& state = library.State();
    wait([&]{ return state.itemsVersion && !library.HasWork(); });
    Check(library.Import({(assets/"static-nature-01196.jpg").wstring(),
                          (assets/"static-nature-01285.jpg").wstring()}), "import two local wallpapers");
    wait([&]{ return state.items.size()==2 && !library.HasWork(); });
    WallpaperPlaylist list(library);
    list.Initialize(nullptr,root.u8string());
    win::wallpaper::ThumbnailLoader gallery;
    gallery.BeginFrame(hwnd,WM_APP+3);
    for (const auto& item : state.items) {
        Check(list.Toggle(item.id) && !item.thumbnail.empty(), "add local image");
        gallery.Get(item.thumbnail,340,191);
    }
    gallery.EndFrame();
    wait([&]{return gallery.Peek(state.items[0].thumbnail) && gallery.Peek(state.items[1].thumbnail);});
    WallpaperSettingsPage page(library,list,{});
    page.Configure(hwnd,WM_APP+4,{});
    page.Refresh("zh-CN");
    win::LayeredSurface surface;
    SettingsCanvas canvas;
    Check(canvas.Initialize("zh-CN"), "transition canvas");
    const auto draw = [&](int pixels, bool warm) {
        Check(SetWindowPos(hwnd,nullptr,0,0,pixels,860,SWP_NOACTIVATE|SWP_NOZORDER) &&
              surface.EnsureSize(pixels,860) && SUCCEEDED(canvas.EnsureRenderTarget(hwnd,120,surface.Dc())),
              "resize layered frame");
        const float width = pixels/1.25f;
        page.SetCoverViewport(470.f,warm ? &gallery : nullptr);
        canvas.BeginFrame(MotionValue::Clock::now(),true);
        canvas.target->BeginDraw();
        canvas.target->Clear(Palette{}.page);
        page.Paint(canvas,{0,width,688,0},false);
        Check(SUCCEEDED(canvas.target->EndDraw()), "paint transition frame");
        canvas.EndFrame();
        GdiFlush();
        const float card = (width-34.f)/3;
        for (int col=0; col<2; ++col) {
            const int x = static_cast<int>((10.f+col*(card+7.f)+card*.25f)*1.25f);
            const int y = static_cast<int>((124.5f+card*.15f)*1.25f);
            const auto* row = surface.Pixels()+pixels*y+x;
            if (std::all_of(row+1,row+42,[&](auto pixel){return pixel==row[0];})) return false;
        }
        return true;
    };
    Check(draw(1096,true), "first frame reuses warm gallery covers");
    wait([&]{return draw(1096,false);});
    for (int width : {1062,1018,958,884,811,732,693,663,626,610,600,594,591,589,588})
        Check(draw(width,false), "loaded covers stay visible throughout the animated resize");
    page.Leave(hwnd);
    library.Close();
}

void Exercise(HWND hwnd, const fs::path& root) {
    WallpaperController library;
    WallpaperPlaylist list(library);
    list.Initialize(nullptr, root.u8string());
    int additions = 0;
    WallpaperSettingsPage page(library, list, [&] { ++additions; });
    page.Configure(hwnd, WM_APP + 1, {});
    page.SetAnimationsEnabled(false);
    page.Refresh("zh-CN");
    const PageBounds b{0, 466, 690, 0};
    const float bottom = page.Bottom(b);
    Check(page.Click(hwnd,b,400,255) && additions == 1, "empty sixth tile opens picker");
    Check(page.Click(hwnd,b,420,108) && additions == 2, "toolbar opens picker");
    auto prefs = list.Get();
    prefs.ids = {"a", "b", "c", "d", "e", "f"};
    Check(list.Save(prefs), "save six");
    page.DataChanged();
    Check(!page.Wheel(b,80,155,-120) && bottom == page.Bottom(b), "six items fit");
    prefs.ids.push_back("g");
    Check(list.Save(prefs), "save seven");
    page.DataChanged();
    Check(bottom == page.Bottom(b) && !page.Wheel(b,80,380,-120), "seventh does not grow card");
    Check(page.Click(hwnd,b,60,158) && page.Drag(hwnd,b,210,160,false), "drag starts");
    page.Cancel(hwnd);
    Check(!page.Dragging() && list.Get().ids == prefs.ids, "cancel keeps order");
    Check(page.Click(hwnd,b,60,158) && page.Drag(hwnd,b,210,160,true), "drop on second tile");
    Check(list.Get().ids[0] == "b" && list.Get().ids[1] == "a", "reorder persisted");
    Check(page.Wheel(b,70,161,-120) && !page.Wheel(b,70,161,-120), "scroll one row then pass wheel to host");
    Check(page.Hover(b,139,227) && page.Click(hwnd,b,139,227), "hover and remove on second row");
    Check(!list.Contains("g") && list.Get().ids.size() == 6 && !page.Wheel(b,80,155,120), "remove seventh and clamp");

    // Exercise the same nested choice menu used by the host, with keys local to this test window.
    const auto choose = [&](float x, float y, WPARAM key) {
        Check(PostMessageW(hwnd,WM_KEYDOWN,key,0) != FALSE, "queue choice");
        if (key != VK_ESCAPE) Check(PostMessageW(hwnd,WM_KEYDOWN,VK_RETURN,0) != FALSE, "queue accept");
        Check(page.Click(hwnd,b,x,y), "open row");
    };
    choose(420,362,VK_ESCAPE);
    Check(list.Get().mode == 0, "cancel unchanged");
    float scroll = 0;
    const auto press = [&](WPARAM key) { Check(page.Key(hwnd,b,key,scroll), "interval key"); };
    Check(page.Click(hwnd,b,248,400), "hour field");
    press('0');
    press(VK_TAB);
    press(VK_NUMPAD0);
    press(VK_TAB);
    press('0');
    Check(list.Get().intervalSeconds == 300, "editing is transactional across fields");
    press(VK_RETURN);
    Check(list.Get().intervalSeconds == 1, "never schedule a zero interval");
    Check(page.Click(hwnd,b,407,400), "seconds field");
    press('3');
    press('0');
    press(VK_LEFT);
    press('2');
    press(VK_ESCAPE);
    Check(list.Get().intervalSeconds == 1, "escape discards all fields");
    Check(page.Click(hwnd,b,328,400), "minute field");
    press('5');
    press('9');
    Check(page.Click(hwnd,b,406,400), "change field without committing");
    press('4');
    press('5');
    press(VK_BACK);
    press('2');
    page.CommitInterval();
    Check(list.Get().intervalSeconds == 59*60+42, "blur saves typed interval");
    Check(page.Click(hwnd,b,248,400), "direct entry");
    press('9');
    press('9');
    press(VK_RIGHT);
    press(VK_UP);
    press(VK_RIGHT);
    press(VK_END);
    press(VK_TAB);
    Check(list.Get().intervalSeconds == 86399, "upper bounds and tab commit");
    Check(page.Click(hwnd,b,248,400), "edit before changing row");
    press('0');
    press(VK_TAB);
    press('1');
    press(VK_TAB);
    press('5');
    choose(420,437,VK_END);
    Check(!list.Get().random && list.Get().intervalSeconds == 65, "other row commits pending edit");
    choose(420,362,VK_DOWN);
    Check(list.Get().mode == 1 && page.Bottom(b) < bottom, "startup hides interval");
    choose(420,362,VK_END);
    Check(list.Get().mode == 2, "manual option");
    choose(420,517,VK_END);
    Check(!list.Get().fade && page.Bottom(b) < bottom, "none hides duration");
    choose(420,517,VK_HOME);
    Check(list.Get().fade && page.Bottom(b) == bottom, "fade restores duration");
    Check(page.Click(hwnd,b,290,555) && page.Drag(hwnd,b,457,555,true), "adjust duration");
    Check(list.Get().durationMs == 3000, "slider upper limit");
    page.Leave(hwnd);
    list.Initialize(nullptr,root.u8string());
    Check(list.Get().mode == 2 && list.Get().durationMs == 3000 && !list.Get().random &&
        list.Get().intervalSeconds == 65 &&
        list.Get().ids.front() == "b" && !list.Contains("g"), "restore after leaving");
    prefs = list.Get();
    prefs.mode = 0;
    Check(list.Save(prefs), "restore timed row");
    SettingsCanvas canvas;
    Check(canvas.Initialize("en") && SUCCEEDED(canvas.EnsureRenderTarget(hwnd,120,nullptr)), "native canvas");
    for (const auto* language : {"en", "zh-TW", "zh-CN"}) {
        page.Refresh(language);
        canvas.SetLanguage(language);
        Check(page.Click(hwnd,{12,408,480,0},345,370), "focus compact interval");
        press('7');
        canvas.BeginFrame(MotionValue::Clock::now(),false);
        canvas.target->BeginDraw();
        canvas.target->Clear(Palette{}.page);
        page.Paint(canvas,{12,408,480,0},true);
        Check(SUCCEEDED(canvas.target->EndDraw()), "paint compact layout at 125%");
        canvas.EndFrame();
        page.Leave(hwnd);
        Check(list.Get().intervalSeconds == 67, "navigation commits typed time");
    }
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    const auto root = fs::current_path() / "wallpaper-page-fixture" /
        (std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    HWND hwnd = CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,600,860,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    int result = 0;
    try {
        Check(hwnd && fs::create_directories(root), "isolated window and profile");
        Exercise(hwnd,root);
        CheckCoverTransition(hwnd,root/"covers-test",argv[1]);
        fs::remove_all(root);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    if (hwnd) DestroyWindow(hwnd);
    CoUninitialize();
    return result;
}
