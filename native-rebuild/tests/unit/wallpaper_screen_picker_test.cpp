#include "apps/settings-shell/wallpaper/screen_picker.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include <iostream>
#include <stdexcept>

namespace {
using namespace lume::remake;
void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void Exercise(HWND window) {
    lume::platform::windows::LayeredSurface surface;
    SettingsCanvas canvas;
    Check(surface.EnsureSize(350,600) && canvas.Initialize("zh-CN") &&
        SUCCEEDED(canvas.EnsureRenderTarget(window,120,surface.Dc())),"offscreen picker canvas");
    // No actor is started. Populate the otherwise read-only projection of this test instance.
    WallpaperController controller;
    auto& screens=const_cast<WallpaperState&>(controller.State()).displays;
    screens.resize(2);
    screens[0].id=0xDEADBEEF12345678ULL;
    screens[0].primary=true;
    screens[0].wallpaperId="local";
    screens[0].state="paused";
    screens[1].id=42;
    ScreenPicker picker;
    std::uint64_t chosen=0;
    bool cancel=false;
    picker.onChoose=[&](const std::string& id,std::uint64_t display,bool applied) {
        Check(id=="local", "selected wallpaper");
        chosen=display;
        cancel=applied;
    };
    const auto paint=[&](const char* language="zh-CN") {
        canvas.SetLanguage(language);
        canvas.target->BeginDraw();
        canvas.target->Clear(D2D1::ColorF(0,0.f));
        picker.Paint(canvas,{},D2D1::RectF(0,0,280,480),controller.State(),language);
        Check(SUCCEEDED(canvas.target->EndDraw()),"render picker at 125 percent");
    };
    const auto show=[&](bool keyboard=false) {
        picker.Show("local",D2D1::RectF(80,400,204,434),keyboard,false);
        paint();
    };
    show();
    Check(picker.Hover(130,325),"first row hover");
    picker.Click(130,325,controller,false);
    Check(!picker.Open() && chosen==screens[0].id && cancel,"paused display cancels by full ID");
    show();
    picker.Click(130,363,controller,false);
    Check(!picker.Open() && chosen==42 && !cancel,"same x selects the second display on next row");
    chosen=0;
    show();
    screens[1].state="playing";
    screens[1].wallpaperId="local";
    picker.Click(130,363,controller,false);
    Check(!picker.Open() && !chosen,"newly applied screen never becomes an unintended stop");
    show(true);
    picker.Key(VK_DOWN,controller,false);
    paint("zh-TW");
    screens.pop_back();
    picker.Key(VK_RETURN,controller,false);
    Check(!picker.Open() && !chosen,"disconnected target never redirects");
    for (unsigned i=1;i<12;++i) {
        WallpaperDisplay d;
        d.id=100+i;
        screens.push_back(d);
    }
    show(true);
    picker.Key(VK_END,controller,false);
    paint("en");
    picker.Key(VK_RETURN,controller,false);
    Check(chosen==111 && !cancel,"keyboard reaches last screen on a short panel");
    show();
    picker.Key(VK_ESCAPE,controller,false);
    Check(!picker.Open(),"escape dismisses the menu");
}
}

int main() {
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    HWND window=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,350,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    int result=0;
    try {
        Check(window!=nullptr,"hidden owner");
        Exercise(window);
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        result=1;
    }
    if (window) DestroyWindow(window);
    CoUninitialize();
    return result;
}
