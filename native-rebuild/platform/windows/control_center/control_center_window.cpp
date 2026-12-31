#include "platform/windows/material/acrylic_background.h"
#include "core/ui/motion.h"
#include "platform/windows/dock/frame_clock.h"
#include "platform/windows/menu_bar/menu_bar_motion.h"
#include "platform/windows/control_center/control_center_window.h"
#include "platform/windows/dock/dock_popup_bounds.h"
#include "platform/windows/control_center/system_controls.h"
#include "platform/windows/control_center/network_controls.h"
#include "platform/windows/control_center/panel_worker.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include "platform/windows/material/material_api.h"
#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/calendar/calendar_todo_ui.h"
#include "platform/windows/rounded_window_surface.h"
#include "platform/windows/text_util.h"
#include <shellapi.h>
#include <windowsx.h>
#include <winrt/base.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <thread>

namespace lume::platform::windows {
namespace cc = control_center;
namespace {
using Json = nlohmann::json;
constexpr wchar_t kClass[]=L"LumeControlCenter", kPasswordClass[]=L"LumeControlCenterPassword";
constexpr UINT kState=WM_APP+0x6f6, kAction=WM_APP+0x6f8,kDismiss=WM_APP+0x6f9;
constexpr UINT kBluetoothState=WM_APP+0x6fb;
constexpr UINT kRevealFrame=WM_APP+0x6fc;
constexpr UINT_PTR kRefreshTimer=1,kContactTimer=2,kMaterialStartTimer=3;
constexpr int kWidth=292,kGap=12,kRowHeight=64,kRowStep=kRowHeight+kGap,kHeight=kRowStep*2+kRowHeight;
constexpr float kCornerRadius=22.f;
enum class Language { Simplified, Traditional, English };
std::atomic<Language> language{Language::Simplified};
std::atomic<ULONGLONG> lastDismiss{0};
std::string Utf8(std::wstring_view value){return lume::text::Utf8(value);}
std::wstring Wide(std::string_view value){return lume::text::Wide(value);}
nlohmann::json Choices(const std::vector<cc::Choice>& items) {
    auto out = nlohmann::json::array();
    for (const auto& item : items) out.push_back({{"id", Utf8(item.id)}, {"name", Utf8(item.name)}});
    return out;
}
Json EncodeBattery(const cc::BatteryStatus& battery) {
    return {{"available", battery.percent >= 0}, {"percent", battery.percent},
            {"charging", battery.charging}, {"plugged", battery.plugged}};
}
nlohmann::json Encode(const cc::State& s) {
    return {{"wifi", {{"available", s.wifi.available}, {"on", s.wifi.on}, {"ssid", Utf8(s.ssid)}, {"signal", s.signal}}},
            {"ethernet", s.ethernet}, {"wifiAdapter",s.wifiAdapter.value_or(true)},
            {"bluetooth", {{"available", s.bluetooth.available}, {"on", s.bluetooth.on}}},
            {"hotspot", {{"available", s.hotspotAvailable}, {"on", s.hotspotOn}, {"reason", Utf8(s.hotspotReason)}}},
            {"airplane", {{"available", s.airplaneAvailable}, {"on", s.airplaneOn}}},
            {"audio", {{"available", s.audioAvailable}, {"volume", s.volume}, {"muted", s.muted}, {"output", Utf8(s.output)},
                       {"outputs", Choices(s.outputs)}}},
            {"brightness", {{"available", s.brightnessAvailable}, {"level", s.brightness}, {"display", Utf8(s.display)},
                            {"displays", Choices(s.displays)}}},
            {"battery", EncodeBattery(s.battery)}};
}
// Windows settings pages the panel may open; anything else is refused.
bool LaunchSettings(HWND owner,const wchar_t* uri){
    SHELLEXECUTEINFOW info{sizeof(info)};info.fMask=SEE_MASK_FLAG_NO_UI;info.hwnd=owner;
    info.lpVerb=L"open";info.lpFile=uri;info.nShow=SW_SHOWNORMAL;
    return ShellExecuteExW(&info)!=FALSE;
}
const wchar_t* SettingsUri(const std::string& page) {
    if (page == "wifi") return L"ms-settings:network-wifi";
    if (page == "bluetooth") return L"ms-settings:bluetooth";
    if (page == "hotspot") return L"ms-settings:network-mobilehotspot";
    if (page == "sound") return L"ms-settings:sound";
    if (page == "display") return L"ms-settings:display";
    if (page == "focus") return L"ms-settings:quiethours";
    if (page == "battery") return L"ms-settings:batterysaver";
    if (page == "wifi-more") return L"ms-settings:network-wifisettings";
    return nullptr;
}
std::string PageName(ControlCenterWindow::Page page){
    using Page=ControlCenterWindow::Page;
    switch(page){
    case Page::Wifi:return "wifi";
    case Page::Bluetooth:return "bluetooth";
    case Page::Sound:return "sound";
    case Page::Display:return "display";
    case Page::Focus:return "focus";
    case Page::Battery:return "battery";
    default:return {};
    }
}

// Control changes stay ordered and consecutive slider values collapse.
// Bluetooth discovery and pairing have their own serial worker.
struct Worker {
    std::weak_ptr<cc::PanelWorker> queue;
    cc::PanelWorker::Generation generation=0;
    std::wstring display;    // selected brightness display (worker only)
    std::string view;        // "", "wifi" or "bluetooth": the open list page (worker only)
    // The newest Wi-Fi connection attempt (worker only).
    std::wstring joining;
    std::string joinStatus;  // started | needs-password | unsupported | failed | connected
    ULONGLONG joinDeadline = 0;
    std::string Execute(cc::PanelWorker::Generation current,const cc::PanelWorker::Job& job) {
            if(generation!=current){generation=current;display.clear();view.clear();joining.clear();joinStatus.clear();joinDeadline=0;}
            bool full = false;
            const auto& v = job.value;
            if (job.key == "refresh") full = v.is_boolean() && v.get<bool>();
            else if (job.key == "wifi" && v.is_boolean()) cc::SetRadio(true, v.get<bool>());
            else if (job.key == "bluetooth" && v.is_boolean()) cc::SetRadio(false, v.get<bool>());
            else if (job.key == "airplane" && v.is_boolean()) cc::SetAirplane(v.get<bool>());
            else if (job.key == "hotspot" && v.is_boolean()) cc::SetHotspot(v.get<bool>());
            else if (job.key == "volume" && v.is_number_integer()) cc::SetVolume(v.get<int>());
            else if (job.key == "mute" && v.is_boolean()) cc::SetMute(v.get<bool>());
            else if (job.key == "output" && v.is_string()) cc::SetOutput(Wide(v.get<std::string>()));
            else if (job.key == "display" && v.is_string()) display = Wide(v.get<std::string>());
            else if (job.key == "brightness" && v.is_number_integer()) cc::SetBrightness(display, v.get<int>());
            else if (job.key == "view" && v.is_string()) {
                view = v.get<std::string>();
                if (view != "wifi" && view != "bluetooth") view.clear();
                if (view == "wifi") cc::ScanNetworks();
            }
            else if (job.key == "scan") cc::ScanNetworks();
            else if (job.key == "disconnect") cc::Disconnect();
            else if (job.key == "connect" && v.is_object() && v.contains("ssid") && v["ssid"].is_string()) {
                if (!joining.empty() && joinStatus == "started" && joining != Wide(v["ssid"].get<std::string>())) cc::ForgetCreatedProfile(joining);
                joining = Wide(v["ssid"].get<std::string>());
                const auto password = v.contains("password") && v["password"].is_string() ? Wide(v["password"].get<std::string>()) : std::wstring{};
                const auto result = cc::Connect(joining, password);
                joinStatus = result == cc::ConnectResult::Started ? "started" : result == cc::ConnectResult::NeedsPassword ? "needs-password" :
                             result == cc::ConnectResult::Unsupported ? "unsupported" : "failed";
                joinDeadline = GetTickCount64() + 15000;
            }
            else return {};
            // Skip the read while more changes for the panel are queued.
            if(const auto active=queue.lock();active&&active->PendingActions(current))return {};
            const auto state = cc::Read(display, full);
            display = state.display;
            auto encoded = Encode(state);
            char accent[8]{};
            std::snprintf(accent, sizeof(accent), "#%06x", static_cast<unsigned>(cc::AccentColor() & 0xffffff));
            encoded["accent"] = accent;
            if (joinStatus == "started") {
                if (cc::ConnectedTo(joining)) joinStatus = "connected";
                else if (GetTickCount64() > joinDeadline) { cc::ForgetCreatedProfile(joining);joinStatus = "failed"; }
            }
            if (!joining.empty()) encoded["join"] = {{"ssid", Utf8(joining)}, {"status", joinStatus}};
            if (view == "wifi") {
                auto rows = nlohmann::json::array();
                if (state.wifi.on || (!state.wifi.available && state.wifiAdapter.value_or(false))) {
                    DWORD error = ERROR_SUCCESS;
                    for (const auto& n : cc::Networks(&error))
                        rows.push_back({{"ssid", Utf8(n.ssid)}, {"signal", n.signal}, {"secured", n.secured}, {"connected", n.connected}, {"known", n.known}});
                    if (error != ERROR_SUCCESS) encoded["wifiListError"] = error;
                }
                encoded["networks"] = rows;
            }
            return encoded.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }
};
std::shared_ptr<cc::PanelWorker> SharedWorker() {
    static const auto worker=[] {
        auto backend=std::make_shared<Worker>();
        auto queue=std::make_shared<cc::PanelWorker>(
            [backend](auto generation,const auto& job){return backend->Execute(generation,job);},
            []{winrt::init_apartment(winrt::apartment_type::multi_threaded);},[] {winrt::uninit_apartment();});
        backend->queue=queue;return queue;
    }();
    return worker;
}
struct BluetoothWorker {
    cc::PanelWorker::Generation generation=0;
    ULONGLONG nextRead=0;
    Json pairResult=Json::object();
    std::string Execute(cc::PanelWorker::Generation current,const cc::PanelWorker::Job& job) {
        if(generation!=current){generation=current;nextRead=0;pairResult.clear();}
        if(job.key=="refresh"){
            // The UI keeps its last snapshot independently of the radio state.
            if(GetTickCount64()<nextRead)return {};
        }else if(job.key=="pair"&&job.value.is_string()&&!job.value.get_ref<const std::string&>().empty()){
            const auto id=job.value.get<std::string>();pairResult={{"id",id},{"success",cc::PairDevice(Wide(id))}};
        }else if(job.key!="retry-devices")return {};
        const auto devices=cc::BluetoothDevices();
        nextRead=GetTickCount64()+(devices.incomplete?15000u:4000u);
        auto rows=Json::array();
        for(const auto& device:devices.devices)
            rows.push_back({{"name",Utf8(device.name)},{"id",Utf8(device.id)},{"connected",device.connected},
                            {"paired",device.paired},{"canPair",!device.paired&&!device.id.empty()}});
        Json result={{"devices",std::move(rows)},{"bluetoothListIncomplete",devices.incomplete}};
        if(!pairResult.empty())result["pair"]=pairResult;
        return result.dump(-1,' ',false,Json::error_handler_t::replace);
    }
};
std::shared_ptr<cc::PanelWorker> SharedBluetoothWorker(){
    static const auto worker=[]{
        auto backend=std::make_shared<BluetoothWorker>();
        return std::make_shared<cc::PanelWorker>(
            [backend](auto generation,const auto& job){return backend->Execute(generation,job);},
            []{winrt::init_apartment(winrt::apartment_type::multi_threaded);},[]{winrt::uninit_apartment();});
    }();
    return worker;
}
}  // namespace

struct ControlCenterWindow::Impl : std::enable_shared_from_this<Impl> {
    struct HitTarget { WidgetRect rect; std::string key; Json value; bool enabled=true; };
    struct Pending { Json value; ULONGLONG until=0; };
    HWND window=nullptr,owner=nullptr,passwordWindow=nullptr,passwordEdit=nullptr;
    HINSTANCE instance=nullptr;
    std::shared_ptr<cc::PanelWorker> worker;
    std::shared_ptr<cc::PanelWorker> bluetoothWorker;
    std::function<bool(HWND,const wchar_t*)> openSettings;
    bool settingsFailed=false,keyboardFocus=false;
    cc::PanelWorker::Generation workerGeneration=0;
    cc::PanelWorker::Generation bluetoothGeneration=0;
    std::unique_ptr<WidgetCanvas> canvas;
    LayeredSurface surface;
    WidgetMaterialRuntime material;
    std::unique_ptr<todo_ui::Surface> passwordSurface;
    Json state=Json::object(),bluetoothState=Json::object();
    std::vector<HitTarget> hits;
    std::optional<HitTarget> pressedTarget;
    std::map<std::string,Pending> pending;
    RECT anchor{};
    dock::Edge edge=dock::Edge::Bottom;
    Material look=Material::Liquid;
    bool closing=false,shown=false,fresh=false,haveState=false,solidFallback=false,highContrast=false;
    int pressed=-1,focus=-1,scroll=0,pickerScroll=0;
    std::string page,picker,dragging,passwordSsid;
    ULONGLONG lastFullRead=0;
    float opacity=1;
    float layoutScale=1;
    using Motion = lume::ui::MotionValue;
    Motion reveal{1.f},navigation{0.f};
    FrameClock revealClock;
    bool revealClockRunning=false;
    // Only a detail opened directly from a status icon has no parent page.
    bool direct=false;
    std::string slidingDetail;
    int panelHeight=kHeight;
    bool fromMenuBar=false,retiring=false,waitingForGlass=false;
    float revealScale=1.f,revealOffset=0.f;
    std::vector<IceMaterialPanel> glassLenses;
    POINT cursor{};
    WidgetBitmap lastFrame;
    WidgetBitmap inputMask;
    std::uint32_t contentGeneration=0;
    struct OutsideState {
        std::atomic<HWND> window{nullptr},password{nullptr};
        std::atomic<cc::PanelWorker::Generation> generation{0};
        std::atomic<DWORD> thread{0};
        std::atomic<bool> stopped{false};
        RECT opener{};
    };
    std::shared_ptr<OutsideState> outside;
    inline static thread_local OutsideState* hookState=nullptr;
    HWND passwordRestore=nullptr;
    ULONGLONG quietUntil=0;

    static bool Contains(HWND window,POINT point){RECT bounds{};return window&&IsWindowVisible(window)&&GetWindowRect(window,&bounds)&&PtInRect(&bounds,point);}
    static LRESULT CALLBACK OutsideMouse(int code,WPARAM message,LPARAM data){
        if(code>=0&&(message==WM_LBUTTONDOWN||message==WM_RBUTTONDOWN||message==WM_MBUTTONDOWN||message==WM_XBUTTONDOWN)){
            const auto point=reinterpret_cast<const MSLLHOOKSTRUCT*>(data)->pt;
            if(const auto state=hookState;state&&!state->stopped.load()){
                const auto window=state->window.load();
                // The non-activating menu bar toggles this button on mouse-up.
                if(window&&!PtInRect(&state->opener,point)&&!Contains(window,point)&&!Contains(state->password.load(),point))
                    PostMessageW(window,kDismiss,static_cast<WPARAM>(state->generation.load()),0);
            }
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
    static bool NavigationKey(DWORD key){
        switch(key){
        case VK_ESCAPE:case VK_UP:case VK_DOWN:case VK_LEFT:case VK_RIGHT:
        case VK_HOME:case VK_END:case VK_PRIOR:case VK_NEXT:
        case VK_TAB:case VK_RETURN:case VK_SPACE:return true;
        default:return false;
        }
    }
    static LRESULT CALLBACK OutsideKeyboard(int code,WPARAM message,LPARAM data){
        if(code>=0&&(message==WM_KEYDOWN||message==WM_SYSKEYDOWN)){
            if(const auto state=hookState;state&&!state->stopped.load()){
                const auto window=state->window.load();
                // The password dialog owns real focus and its own edit/navigation keys.
                if(window&&!state->password.load()){
                    const auto key=reinterpret_cast<const KBDLLHOOKSTRUCT*>(data)->vkCode;
                    const bool alt=GetAsyncKeyState(VK_MENU)<0,win=GetAsyncKeyState(VK_LWIN)<0||GetAsyncKeyState(VK_RWIN)<0;
                    // System chords (Alt+Tab, Alt+Enter, Win+D, Win+Insert) dismiss
                    // the quiet panel and still reach Windows/the game untouched.
                    if(key==VK_LWIN||key==VK_RWIN||alt||win){
                        if(NavigationKey(key)||key==VK_LWIN||key==VK_RWIN)
                            PostMessageW(window,kDismiss,static_cast<WPARAM>(state->generation.load()),0);
                        return CallNextHookEx(nullptr,code,message,data);
                    }
                    if(GetAsyncKeyState(VK_CONTROL)<0)return CallNextHookEx(nullptr,code,message,data);
                    if(NavigationKey(key)){
                        // The panel never becomes foreground: feed its own keyboard
                        // navigation through the same WM_KEYDOWN path and keep the
                        // key away from the fullscreen game underneath.
                        PostMessageW(window,WM_KEYDOWN,key,0x00000001);
                        return 1;
                    }
                }
            }
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
    void WatchOutside(){
        if(outside)return;
        auto watcher=std::make_shared<OutsideState>();watcher->window=window;watcher->password=passwordWindow;watcher->generation=workerGeneration;outside=watcher;
        if(fromMenuBar)watcher->opener=anchor;
        // Low-level callbacks must keep pumping even while the UI initializes
        // a glass scene or paints an input popup. The thread owns no UI state.
        try{std::thread([watcher]{
            MSG message{};PeekMessageW(&message,nullptr,WM_USER,WM_USER,PM_NOREMOVE);watcher->thread=GetCurrentThreadId();
            if(watcher->stopped)return;hookState=watcher.get();
            const auto mouse=SetWindowsHookExW(WH_MOUSE_LL,OutsideMouse,GetModuleHandleW(nullptr),0);
            const auto keyboard=SetWindowsHookExW(WH_KEYBOARD_LL,OutsideKeyboard,GetModuleHandleW(nullptr),0);
            if(mouse||keyboard){while(!watcher->stopped&&GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}}
            if(keyboard)UnhookWindowsHookEx(keyboard);
            if(mouse)UnhookWindowsHookEx(mouse);
            hookState=nullptr;
        }).detach();}catch(...){outside.reset();}
    }
    void StopWatchingOutside(){
        if(const auto watcher=std::exchange(outside,{})){watcher->stopped=true;watcher->window=nullptr;watcher->password=nullptr;
            if(const auto thread=watcher->thread.load())PostThreadMessageW(thread,WM_QUIT,0,0);}
    }
    void BindWorker(){
        if(!workerGeneration)workerGeneration=worker->Bind([weak=weak_from_this()](auto generation){const auto self=weak.lock();return self&&self->window&&!self->closing&&PostMessageW(self->window,kState,static_cast<WPARAM>(generation),0)!=FALSE;});
    }
    void StopBluetooth(bool keepRows=false){
        if(bluetoothGeneration)bluetoothWorker->Unbind(std::exchange(bluetoothGeneration,0));
        if(!keepRows)bluetoothState.clear();
    }
    void ReadBluetooth(std::string key="refresh",Json value=false){
        if(!bluetoothWorker)return;
        if(!shown||page!="bluetooth"||!Group("bluetooth").value("on",false)||!On("bluetooth")){StopBluetooth(slidingDetail=="bluetooth"&&page.empty());return;}
        if(!bluetoothGeneration)bluetoothGeneration=bluetoothWorker->Bind([weak=weak_from_this()](auto generation){
            const auto self=weak.lock();return self&&self->window&&!self->closing&&PostMessageW(self->window,kBluetoothState,static_cast<WPARAM>(generation),0)!=FALSE;
        });
        bluetoothWorker->Push(bluetoothGeneration,{std::move(key),std::move(value)});
    }
    void ReadState(){
        BindWorker();const auto now=GetTickCount64();const bool full=!lastFullRead||now-lastFullRead>=30000;
        if(full)lastFullRead=now;worker->Push(workerGeneration,{"refresh",full});
    }
    bool Prewarm(){if(!window||closing)return false;if(!haveState&&!workerGeneration)ReadState();return true;}
    void Dismiss(){
        if(!fromMenuBar){POINT point{};lastDismiss=GetCursorPos(&point)&&PtInRect(&anchor,point)?GetTickCount64():0;}
        RequestClose();
    }

    std::wstring T(const wchar_t* simplified,const wchar_t* traditional,const wchar_t* english)const{
        const auto value=language.load(std::memory_order_relaxed);
        return value==Language::English?english:value==Language::Traditional?traditional:simplified;
    }
    unsigned Dpi()const{return window?GetDpiForWindow(window):GetDpiForSystem();}
    Json Group(const char* key)const{const auto found=state.find(key);return found!=state.end()&&found->is_object()?*found:Json::object();}
    bool Available(const char* key)const{return fresh&&Group(key).value("available",false);}
    Json Value(const std::string& key,Json actual){
        const auto found=pending.find(key);if(found==pending.end())return actual;
        if(found->second.value==actual||GetTickCount64()>found->second.until){pending.erase(found);return actual;}
        return found->second.value;
    }
    bool On(const std::string& key){const auto group=Group(key.c_str());return Value(key,group.value("on",false)).get<bool>();}
    std::uint32_t Accent()const{
        const auto text=state.value("accent",std::string{});
        if(text.size()==7&&text[0]=='#'){unsigned color=0;if(std::sscanf(text.c_str()+1,"%x",&color)==1)return color&0xffffff;}
        return 0x0067c0;
    }
    bool Glass()const{return look==Material::Liquid||look==Material::Frosted;}
    bool UseGlass()const{return Glass()&&!solidFallback&&!highContrast;}
    void ReadContrast(){
        HIGHCONTRASTW value{sizeof(value)};
        highContrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(value),&value,0)&&(value.dwFlags&HCF_HIGHCONTRASTON);
    }
    static std::uint32_t SystemColor(int index){
        const auto color=GetSysColor(index);return (GetRValue(color)<<16)|(GetGValue(color)<<8)|GetBValue(color);
    }
    void Push(std::string key,Json value){
        if(!shown||!workerGeneration)return;
        if(bluetoothWorker&&(key=="pair"||key=="retry-devices")){ReadBluetooth(std::move(key),std::move(value));return;}
        if(key=="volume"||key=="brightness"||key=="mute"||key=="wifi"||key=="bluetooth"||key=="hotspot"||key=="airplane")
            pending[key]={value,GetTickCount64()+2500};
        if(key=="bluetooth")StopBluetooth();
        worker->Push(workerGeneration,{std::move(key),std::move(value)});
    }
    const Json& Devices()const{return bluetoothWorker?bluetoothState:state;}
    static int RowCount(const Json& source,const char* key){
        const auto rows=source.find(key);
        return rows!=source.end()&&rows->is_array()?static_cast<int>(rows->size()):0;
    }
    int DetailHeight(const std::string& detail){
        if(!fromMenuBar||detail.empty())return kHeight;
        // The detail grid is 372 units wide; the popup is 292 DIPs wide.
        int body=48;
        if(detail=="bluetooth"){
            const auto& list=Devices();
            if(fresh&&Available("bluetooth")&&On("bluetooth")&&list.contains("devices")){
                const bool retry=list.value("bluetoothListIncomplete",false);
                const auto count=RowCount(list,"devices");
                bool paired=false,nearby=false;
                for(const auto& device:list.at("devices"))if(device.is_object()){
                    if(device.value("paired",false)||device.value("connected",false))paired=true;else nearby=true;
                }
                body=(count?44*std::min(5,count)+22*(paired+nearby):retry?44:0)+(retry?40:0);
            }
        }else if(detail=="wifi"){
            const auto count=On("wifi")&&!state.value("wifiListError",0u)?RowCount(state,"networks"):0;
            body=(count?std::min(count,5)*42:48)+42+(state.value("ethernet",false)?26:0);
        }else if(detail=="display"||detail=="sound"){
            const bool audio=detail=="sound";
            body=44*std::clamp(RowCount(Group(audio?"audio":"brightness"),audio?"outputs":"displays"),1,5);
        }
        return static_cast<int>(std::ceil((104+body)*kWidth/372.f));
    }
    int PanelHeight(){
        if(slidingDetail.empty())return DetailHeight(page);
        return std::max(kHeight,DetailHeight(slidingDetail));
    }
    void Place(){
        if(!window)return;const int dpi=static_cast<int>(Dpi());
        MONITORINFO monitor{sizeof(monitor)};const POINT centre{(anchor.left+anchor.right)/2,anchor.top};
        if(!GetMonitorInfoW(MonitorFromPoint(centre,MONITOR_DEFAULTTONEAREST),&monitor))return;
        auto area=monitor.rcWork;const LONG margin=MulDiv(8,dpi,96);
        InflateRect(&area,-margin,-margin);
        const auto inside=SpaceInsideDock(area,anchor,edge,MulDiv(kGap,dpi,96));
        const float widthScale=static_cast<float>(std::max<LONG>(1,area.right-area.left))/MulDiv(kWidth,dpi,96);
        panelHeight=PanelHeight();
        const float heightScale=static_cast<float>(std::max<LONG>(1,area.bottom-area.top))/MulDiv(panelHeight,dpi,96);
        layoutScale=std::min({1.f,widthScale,heightScale});
        const LONG width=std::max<LONG>(1,static_cast<LONG>(MulDiv(kWidth,dpi,96)*layoutScale));
        const LONG height=std::max<LONG>(1,static_cast<LONG>(MulDiv(panelHeight,dpi,96)*layoutScale));
        const bool fits=inside.right-inside.left>=width&&inside.bottom-inside.top>=height;
        const auto origin=DockPopupOrigin(fits?inside:area,anchor,edge,width,height);
        SetWindowPos(window,HWND_TOPMOST,origin.x,origin.y,width,height,SWP_NOACTIVATE);
    }
    bool UpdateMaterial(){
        if(!window||closing||!shown||!UseGlass()||lastFrame.pixels.empty())return false;
        IceMaterialParameters parameters{};parameters.size=sizeof(parameters);parameters.owner=window;
        parameters.frosted=look==Material::Frosted;parameters.opticalProfile=look==Material::Frosted?1u:3u;
        parameters.studioScope=lume::platform::windows::glass_scope::Dock; // Opened from the Dock: one glass with it.
        parameters.opacityEnabled=1;parameters.opacity=opacity;parameters.lightForeground=1;parameters.cornerRadius=0;
        RECT rect{};GetClientRect(window,&rect);
        parameters.contentEnabled=1;parameters.contentWidth=rect.right*96.f/Dpi();parameters.contentHeight=rect.bottom*96.f/Dpi();
        parameters.contentPixels=lastFrame.pixels.data();parameters.contentPixelWidth=lastFrame.width;parameters.contentPixelHeight=lastFrame.height;parameters.contentGeneration=contentGeneration;
        std::vector<IceMaterialPanel> scaled;
        scaled.reserve(glassLenses.size());
        const float scale=layoutScale*revealScale;
        for(const auto& lens:glassLenses)
            scaled.push_back({revealOffset+lens.x*scale,lens.y*scale,lens.width*scale,lens.height*scale,lens.radius*scale});
        parameters.lenses=scaled.data();parameters.lensCount=static_cast<std::uint32_t>(scaled.size());
        MaterialContact(window,rect.right*96.f/Dpi(),rect.bottom*96.f/Dpi(),Dpi(),parameters.contactX,parameters.contactY);
        BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);parameters.reducedMotion=!animations;
        return material.State()==WidgetMaterialState::Detached?material.Attach(parameters):material.Update(parameters);
    }
    int HitAt(float x,float y)const{
        for(std::size_t i=hits.size();i>0;--i){const auto& h=hits[i-1];if(x>=h.rect.x&&y>=h.rect.y&&x<h.rect.x+h.rect.width&&y<h.rect.y+h.rect.height)return static_cast<int>(i-1);}
        return -1;
    }
    void Hit(WidgetRect rect,std::string key,Json value={},bool enabled=true){hits.push_back({rect,std::move(key),std::move(value),enabled});}
    void Text(const std::wstring& text,WidgetRect rect,float size=13,float alpha=1,bool bold=false,WidgetTextAlign align=WidgetTextAlign::Left){
        auto display=text;
        if(canvas->MeasureText(display,size,bold)>rect.width){
            const auto ellipsis=std::wstring(L"…");std::size_t low=0,high=display.size();
            while(low<high){const auto middle=(low+high+1)/2;if(canvas->MeasureText(display.substr(0,middle)+ellipsis,size,bold)<=rect.width)low=middle;else high=middle-1;}
            if(low&&display[low-1]>=0xd800&&display[low-1]<=0xdbff)--low;display=display.substr(0,low)+ellipsis;
        }
        if(UseGlass()&&look==Material::Liquid){auto shadow=rect;shadow.y+=1;canvas->Text(display,shadow,size,0x000000,alpha*.5f,bold,align);}
        canvas->Text(display,rect,size,highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffff,alpha,bold,align);
    }
    void Panel(WidgetRect rect,float radius,float alpha=.075f){
        if(UseGlass()&&glassLenses.size()<16)glassLenses.push_back({rect.x,rect.y,rect.width,rect.height,radius});
        if(look==Material::Acrylic&&!highContrast){PaintAcrylic(*canvas,window,glass_scope::Dock,rect,radius);return;}
        if(highContrast){canvas->Rounded(rect,radius,SystemColor(COLOR_WINDOWTEXT));canvas->Rounded({rect.x+1,rect.y+1,rect.width-2,rect.height-2},std::max(0.f,radius-1),SystemColor(COLOR_WINDOW));return;}
        canvas->Rounded(rect,radius,UseGlass()?0x121418:0x34404c,UseGlass()?.26f:1.f);
        (void)alpha;
    }
    void Glyph(const std::string& key,float x,float y,float alpha=1,int level=4,std::uint32_t color=0xffffffffu){
        if(color==0xffffffffu)color=highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffffu;
        auto& c=*canvas;const auto line=[&](float a,float b,float d,float e,float thickness=1.6f){c.Line(x+a,y+b,x+d,y+e,color,alpha,thickness);};
        if(key=="wifi"){
            for(int i=0;i<3;++i)c.AnnularSector(x+10,y+16,static_cast<float>(3+i*4),static_cast<float>(4.6+i*4),-45,90,color,alpha*(level>=i+2?1.f:.28f));
            c.Ellipse({x+8.4f,y+14.4f,3.2f,3.2f},color,alpha);
        }else if(key=="bluetooth"){line(9,1,9,19);line(9,1,16,7);line(16,7,4,17);line(4,3,16,13);line(16,13,9,19);}
        else if(key=="hotspot"){c.Ellipse({x+8,y+8,4,4},color,alpha);c.AnnularSector(x+10,y+10,5,6.5f,20,140,color,alpha);c.AnnularSector(x+10,y+10,5,6.5f,200,140,color,alpha);c.AnnularSector(x+10,y+10,9,10.5f,20,140,color,alpha);c.AnnularSector(x+10,y+10,9,10.5f,200,140,color,alpha);}
        else if(key=="airplane"){c.Polygon({x+9,y+1,x+11,y+1,x+12,y+8,x+19,y+12,x+19,y+14,x+11,y+12,x+11,y+17,x+14,y+19,x+14,y+20,x+10,y+19,x+6,y+20,x+6,y+19,x+9,y+17,x+9,y+12,x+1,y+14,x+1,y+12,x+8,y+8},color,alpha);}
        else if(key=="sun"){c.AnnularSector(x+10,y+10,3,4.5f,0,360,color,alpha);for(int i=0;i<8;++i){const float angle=i*3.14159265f/4;c.Line(x+10+7*std::cos(angle),y+10+7*std::sin(angle),x+10+10*std::cos(angle),y+10+10*std::sin(angle),color,alpha,1.5f);}}
        else if(key=="volume"||key=="muted"){c.Polygon({x+2,y+7,x+6,y+7,x+11,y+3,x+11,y+17,x+6,y+13,x+2,y+13},color,alpha);if(key=="muted"){line(14,7,19,13);line(19,7,14,13);}else{c.AnnularSector(x+9,y+10,5,6.5f,45,90,color,alpha);c.AnnularSector(x+9,y+10,9,10.5f,45,90,color,alpha);}}
        else if(key=="back"){line(13,3,6,10);line(6,10,13,17);}
        else if(key=="right"){line(7,4,13,10);line(13,10,7,16);}
    }
    void Button(WidgetRect rect,const std::wstring& text,std::string key,Json value={},bool enabled=true){
        Panel(rect,10,enabled?.08f:.03f);Text(text,{rect.x+8,rect.y,rect.width-16,rect.height},12,enabled?1.f:.4f,false,WidgetTextAlign::Center);
        Hit(rect,std::move(key),std::move(value),enabled);
    }
    void Tile(float x,float y,const std::string& key,const std::wstring& title,const std::wstring& subtitle,bool detail){
        const bool available=Available(key.c_str()),on=On(key);const float alpha=available?1.f:.45f;
        if(on&&available)canvas->Rounded({x,y,165,72},18,Accent());else Panel({x,y,165,72},18);
        canvas->Ellipse({x+12,y+19,34,34},0xffffff,.10f*alpha);Glyph(key,x+19,y+26,alpha);
        Text(title,{x+56,y+14,detail?70.f:100.f,24},13.5f,alpha,true);
        Text(subtitle,{x+56,y+41,detail?70.f:100.f,18},11.5f,alpha*.68f);
        Hit({x,y,detail?127.f:165.f,72},key,!on,available);
        if(detail){canvas->Line(x+127,y+1,x+127,y+71,0xffffff,.1f);Glyph("right",x+136,y+26,1.f);
            Hit({x+127,y,38,72},"page",key);}
    }
    void Slider(float y,const char* key,const char* group,const std::string& glyph){
        const auto info=Group(group);const bool available=fresh&&info.value("available",false);
        const bool audio=std::string_view(key)=="volume";
        Panel({0,y,kWidth,kRowHeight},kRowHeight/2.f,available?.06f:.04f);
        Text(audio?T(L"声音",L"聲音",L"Sound"):T(L"显示器",L"顯示器",L"Display"),{16,y+5,220,22},13.5f,1,true);
        Glyph("right",260,y+7,.7f);Hit({248,y+3,42,26},"page",audio?"sound":"display");
        const bool muted=std::string(key)=="volume"&&Value("mute",info.value("muted",false)).get<bool>();
        Glyph(muted?"muted":glyph,14,y+34,available?1.f:.45f);
        if(!available){Text(audio?T(L"没有可用的音频输出",L"沒有可用的音訊輸出",L"No audio output"):T(L"当前显示器不支持调节亮度",L"目前的顯示器不支援亮度調整",L"Brightness unavailable"),{40,y+28,238,28},11,.55f);return;}
        const int value=std::clamp(Value(key,info.value(std::string(key)=="volume"?"volume":"level",0)).get<int>(),0,100);
        const auto foreground=highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffffu;
        canvas->Rounded({40,y+42,208,5},2.5f,foreground,.24f);canvas->Rounded({40,y+42,208*value/100.f,5},2.5f,foreground);
        canvas->Ellipse({35+208*value/100.f,y+39,11,11},foreground);
        Glyph(audio?"volume":"sun",260,y+34,.8f);
        Hit({36,y+28,216,34},std::string("slider:")+key,{},available);
        if(audio)Hit({3,y+28,32,32},"mute",!muted);
    }
    void RadioCard(float left,const std::string& glyph,const std::wstring& title,const std::wstring& subtitle){
        const WidgetRect rect{left,0,(kWidth-kGap)/2.f,kRowHeight};
        Panel(rect,rect.height/2,.12f);
        const bool available=Available(glyph.c_str()),on=On(glyph)&&available;
        const auto circle=highContrast?SystemColor(on?COLOR_HIGHLIGHT:COLOR_WINDOWTEXT):0xffffffu;
        const auto icon=highContrast?SystemColor(on?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):on?Accent():0xffffffu;
        canvas->Ellipse({rect.x+10,rect.y+12,40,40},circle,on?1.f:.12f);
        Glyph(glyph,rect.x+20,rect.y+22,available?1.f:.45f,4,icon);
        Text(title,{rect.x+60,rect.y+8,rect.width-66,25},13,1,true);
        Text(subtitle,{rect.x+60,rect.y+32,rect.width-66,21},10.5f,.7f);
        Hit({rect.x+4,rect.y+4,50,rect.height-8},glyph,!on,available);
        Hit({rect.x+54,rect.y,rect.width-54,rect.height},"page",glyph);
    }
    void Main(){
        const auto wifi=Group("wifi");
        const auto networkTitle=L"Wi-Fi";
        const auto sub=[&](const char* key){
            if(!fresh)return T(L"正在读取…",L"正在讀取…",L"Loading…");
            if(!Available(key)){
                if(std::string_view(key)=="wifi"&&state.value("wifiAdapter",true))return T(L"状态未知",L"狀態未知",L"Status unknown");
                return T(L"不可用",L"無法使用",L"Unavailable");
            }
            return On(key)?T(L"已开启",L"已開啟",L"On"):T(L"已关闭",L"已關閉",L"Off");
        };
        const auto networkSub=wifi.value("ssid",std::string{}).empty()?sub("wifi"):Wide(wifi.value("ssid",std::string{}));
        RadioCard(0,"wifi",networkTitle,networkSub);
        RadioCard((kWidth+kGap)/2.f,"bluetooth",T(L"蓝牙",L"藍牙",L"Bluetooth"),sub("bluetooth"));
        Slider(kRowStep,"brightness","brightness","sun");
        Slider(kRowStep*2,"volume","audio","volume");
    }
    std::wstring BatteryText() const {
        const auto power = Group("battery");
        const int percent = power.value("percent", -1);
        if (!power.value("available", false) || percent < 0)
            return T(L"此电脑未报告电池状态", L"此電腦未回報電池狀態", L"Battery status unavailable");
        const bool plugged = power.value("plugged", false);
        std::wstring status;
        if (plugged && percent == 100) status = T(L"电量已满", L"電量已滿", L"Fully charged");
        else if (power.value("charging", false)) status = T(L"正在充电", L"充電中", L"Charging");
        else if (plugged) status = T(L"已接通电源，未充电", L"已接上電源，未充電", L"Plugged in, not charging");
        else status = T(L"电池供电", L"電池供電", L"On battery");
        return std::to_wstring(percent) + L"%  " + status;
    }
    void Divider(float y){
        canvas->Line(20,y,352,y,highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffffu,highContrast?1.f:.2f,1.f);
    }
    void Header(const std::wstring& title){
        if(!direct){Glyph("back",fromMenuBar?14.f:20.f,fromMenuBar?16.f:22.f);Hit(fromMenuBar?WidgetRect{6,6,37,40}:WidgetRect{16,16,32,32},"back");}
        Text(title,{direct?20.f:fromMenuBar?46.f:60.f,fromMenuBar?10.f:16.f,230,32},fromMenuBar?17.f:16.f,1,true);
        if(fromMenuBar)Divider(52);
    }
    void SettingsLink(float y,const std::wstring& title,const std::string& key,float width=340){
        Text(settingsFailed?T(L"设置未能打开，重试",L"無法開啟設定，重試",L"Couldn't open settings. Retry"):title,
            {20,y,width-8,38},15,.96f);
        Hit({16,y,width,38},"settings",key);
    }
    void RowAction(float y,const std::wstring& label,const char* key,const Json& value,bool enabled){
        if(!fromMenuBar){Button({270,y+6,76,32},label,key,value,enabled);return;}
        const WidgetRect r{253,y+2,103,38};
        Text(label,{r.x,r.y,r.width-5,r.height},15,enabled?.95f:.42f,false,WidgetTextAlign::Right);
        Hit(r,key,value,enabled);
    }
    void OtherDetails(float height,const std::string& detail){
        const bool audio=detail=="sound",display=detail=="display",battery=detail=="battery";
        const auto title=audio?T(L"声音",L"聲音",L"Sound"):display?T(L"显示器",L"顯示器",L"Display"):
            battery?T(L"电池",L"電池",L"Battery"):T(L"专注设置",L"專注設定",L"Focus settings");
        Header(title);
        if(!fromMenuBar)Button({16,height-44,340,34},settingsFailed?T(L"设置未能打开，重试",L"無法開啟設定，重試",L"Couldn't open settings. Retry"):
            T(L"打开 Windows 设置",L"開啟 Windows 設定",L"Open Windows settings"),"settings",detail);
        if(audio||display){
            const auto info=Group(audio?"audio":"brightness");
            const char* list=audio?"outputs":"displays";const char* key=audio?"output":"display";
            const auto choices=info.value(list,Json::array());
            const float top=fromMenuBar?56.f:64.f,step=fromMenuBar?44.f:48.f;
            const int visible=std::max(1,static_cast<int>((height-top-46)/step));
            scroll=std::clamp(scroll,0,std::max(0,static_cast<int>(choices.size())-visible));
            if(choices.empty())Text(audio?T(L"没有可用的音频输出",L"沒有可用的音訊輸出",L"No audio output"):
                T(L"未发现可调节亮度的显示器",L"找不到可調整亮度的顯示器",L"No adjustable display"),{16,top,340,fromMenuBar?42.f:70.f},13,.7f,false,WidgetTextAlign::Center);
            for(int i=0;i<visible&&i+scroll<static_cast<int>(choices.size());++i){
                const auto& choice=choices[static_cast<std::size_t>(i+scroll)];
                const auto id=choice.value("id",std::string{});
                const auto label=Wide(choice.value("name",std::string{}));
                const bool selected=id==info.value(key,std::string{});
                const WidgetRect row{16,top+i*step,340,42};
                if(!fromMenuBar){Button(row,(selected?L"✓  ":L"")+label,key,id,fresh);continue;}
                const float cy=row.y+21;
                const auto ink=highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffffu;
                if(audio)Glyph("volume",22,cy-10);
                else{
                    canvas->OutlineRounded({21,cy-9,22,14},2.5f,ink,1.6f);
                    canvas->Line(32,cy+5,32,cy+9,ink,1,1.8f);
                    canvas->Rounded({26,cy+8,12,1.8f},.9f,ink);
                }
                Text(label,{56,row.y,258,42},15.5f,fresh?1.f:.65f);
                if(selected){
                    canvas->Line(329,cy,334,cy+5,ink,1,2);
                    canvas->Line(333.5f,cy+5,344,cy-6,ink,1,2);
                }
                Hit(row,key,id,fresh);
            }
        }else{
            const auto text=battery?BatteryText():T(L"在 Windows 设置中选择专注与通知方式。",L"在 Windows 設定中選擇專注與通知方式。",L"Choose focus and notification options in Windows Settings.");
            if(fromMenuBar)Text(text,{20,54,332,46},14,.9f);
            else Text(text,{24,72,324,120},14,.8f,false,WidgetTextAlign::Center);
        }
        if(fromMenuBar){
            Divider(height-46);
            SettingsLink(height-43,title+T(L"设置…",L"設定…",L" settings…"),detail);
        }
    }
    void BluetoothDetails(float height){
        Header(T(L"蓝牙",L"藍牙",L"Bluetooth"));
        const bool available=Available("bluetooth"),on=On("bluetooth");
        if(fromMenuBar){
            if(height>120)Divider(height-46);
            SettingsLink(height-43,T(L"蓝牙设置…",L"藍牙設定…",L"Bluetooth settings…"),"bluetooth");
        }else{
            const auto track=highContrast?SystemColor(on?COLOR_HIGHLIGHT:COLOR_GRAYTEXT):on?Accent():0x697079u;
            canvas->Rounded({306,22,48,25},12.5f,track,available?1.f:.4f);
            canvas->Ellipse({on?331.f:309.f,25,19,19},highContrast?SystemColor(COLOR_HIGHLIGHTTEXT):0xffffffu,available?1.f:.5f);
            Hit({300,16,56,36},"bluetooth",!on,available);
            Text(settingsFailed?T(L"无法打开蓝牙设置，请重试",L"無法開啟藍牙設定，請重試",L"Couldn't open Bluetooth settings. Retry"):
                T(L"蓝牙设置…",L"藍牙設定…",L"Bluetooth settings…"),{20,55,328,37},13,.9f);
            Hit({16,54,340,40},"settings","bluetooth");
            canvas->Line(20,99,352,99,highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffffu,.16f);
        }
        const auto& list=Devices();
        const auto rows=list.value("devices",Json::array());
        const bool incomplete=list.value("bluetoothListIncomplete",false);
        const float top=fromMenuBar?56.f:106.f,bottom=height-(fromMenuBar?46.f:8.f);
        if(fromMenuBar&&bottom-top<16)return;
        std::wstring message;
        if(!fresh)message=T(L"正在读取蓝牙状态…",L"正在讀取藍牙狀態…",L"Reading Bluetooth status…");
        else if(!available)message=T(L"蓝牙当前不可用",L"藍牙目前無法使用",L"Bluetooth unavailable");
        else if(!on)message=fromMenuBar?
            T(L"蓝牙已关闭，可在设置中开启",L"藍牙已關閉，可在設定中開啟",L"Bluetooth is off. Enable it in settings."):
            T(L"蓝牙已关闭",L"藍牙已關閉",L"Bluetooth is off");
        else if(!list.contains("devices"))message=T(L"正在查找设备…",L"正在尋找裝置…",L"Looking for devices…");
        else if(rows.empty())message=incomplete?T(L"设备列表读取失败，请重试",L"無法讀取裝置清單，請重試",L"Couldn't read devices. Try again."):
            T(L"未发现蓝牙设备",L"找不到藍牙裝置",L"No Bluetooth devices found");
        if(!message.empty()){
            Text(message,{20,top,332,std::max(20.f,bottom-top-(incomplete?44.f:0.f))},13,.65f,false,WidgetTextAlign::Center);
            if(incomplete&&available&&on)Button({115,bottom-38,142,32},T(L"重新查找设备",L"重新尋找裝置",L"Find devices again"),"retry-devices");
            return;
        }
        struct DeviceItem { const Json* device; std::wstring heading; };
        std::vector<DeviceItem> items;
        for(bool saved:{true,false}){
            bool heading=false;
            for(const auto& row:rows){
                if(!row.is_object()||(row.value("paired",false)||row.value("connected",false))!=saved)continue;
                if(!heading){items.push_back({nullptr,saved?T(L"我的设备",L"我的裝置",L"My devices"):T(L"附近设备",L"附近裝置",L"Nearby devices")});heading=true;}
                items.push_back({&row,{}});
            }
        }
        const float footer=incomplete?40.f:0.f,viewport=std::max(1.f,bottom-top-footer);
        float content=0;for(const auto& item:items)content+=item.device?44.f:22.f;
        const float maximum=std::max(0.f,content-viewport);
        scroll=std::clamp(scroll,0,static_cast<int>(std::ceil(maximum/44.f)));
        float y=top-std::min(maximum,scroll*44.f);
        canvas->PushClip({16,top,340,viewport});
        for(const auto& item:items){
            const float rowHeight=item.device?44.f:22.f;
            if(y>=top&&y+rowHeight<=top+viewport){
                if(!item.device)Text(item.heading,{20,y,328,22},11.5f,.65f,true);
                else{
                    const auto& row=*item.device;
                    const auto id=row.value("id",std::string{});
                    const bool connected=row.value("connected",false),paired=row.value("paired",false);
                    const bool canPair=row.value("canPair",false)&&!id.empty()&&!paired&&!connected;
                    canvas->Ellipse({24,y+8,28,28},highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffffu,.13f);
                    Glyph("bluetooth",28,y+12,.8f);
                    auto name=Wide(row.value("name",std::string{}));
                    if(name.empty())name=T(L"未命名设备",L"未命名裝置",L"Unnamed device");
                    Text(name,{62,y+1,canPair?(fromMenuBar?187.f:196.f):284.f,23},fromMenuBar?15.f:13.f,1,!fromMenuBar);
                    // The existing reader may return false when Windows omits
                    // IsConnected. A paired device is not thereby disconnected.
                    std::wstring status=connected?T(L"已连接",L"已連線",L"Connected"):paired?
                        T(L"已配对",L"已配對",L"Paired"):
                        row.contains("paired")?T(L"未配对",L"未配對",L"Not paired"):T(L"状态未知",L"狀態未知",L"Status unknown");
                    const auto result=list.value("pair",Json::object());
                    if(result.value("id",std::string{})==id&&!result.value("success",true))status=T(L"请在 Windows 设置中配对",L"請在 Windows 設定中配對",L"Pair in Windows settings");
                    Text(status,{62,y+24,canPair&&fromMenuBar?187.f:284.f,18},fromMenuBar?12.f:10.5f,.72f);
                    if(canPair&&y>=top&&y+rowHeight<=top+viewport)
                        RowAction(y,T(L"配对",L"配對",L"Pair"),"pair",id,available&&on);
                }
            }
            y+=rowHeight;
        }
        canvas->PopClip();
        if(incomplete)Button({115,bottom-34,142,30},T(L"重新查找设备",L"重新尋找裝置",L"Find devices again"),"retry-devices",{},available&&on);
    }
    void PaintKeyboardFocus(){
        if(!keyboardFocus||focus<0||static_cast<std::size_t>(focus)>=hits.size())return;
        const auto& hit=hits[static_cast<std::size_t>(focus)];if(!hit.enabled)return;
        const auto color=highContrast?SystemColor(COLOR_HIGHLIGHT):0xaec1ffu;
        if(hit.key.rfind("slider:",0)==0){
            const auto key=hit.key.substr(7);const bool audio=key=="volume";
            const auto info=Group(audio?"audio":"brightness");
            const int value=std::clamp(Value(key,info.value(audio?"volume":"level",0)).get<int>(),0,100);
            canvas->AnnularSector(40.5f+208*value/100.f,hit.rect.y+16.5f,8.f,10.f,0,360,color,.9f);
            return;
        }
        const auto r=hit.rect;const float left=r.x+2,top=r.y+2,right=r.x+r.width-2,bottom=r.y+r.height-2;
        const float radius=std::min({8.f,(right-left)/2,(bottom-top)/2}),stroke=1.2f;
        canvas->Line(left+radius,top,right-radius,top,color,1,stroke);
        canvas->Line(left+radius,bottom,right-radius,bottom,color,1,stroke);
        canvas->Line(left,top+radius,left,bottom-radius,color,1,stroke);
        canvas->Line(right,top+radius,right,bottom-radius,color,1,stroke);
        canvas->AnnularSector(left+radius,top+radius,radius-stroke/2,radius+stroke/2,270,90,color);
        canvas->AnnularSector(right-radius,top+radius,radius-stroke/2,radius+stroke/2,0,90,color);
        canvas->AnnularSector(right-radius,bottom-radius,radius-stroke/2,radius+stroke/2,90,90,color);
        canvas->AnnularSector(left+radius,bottom-radius,radius-stroke/2,radius+stroke/2,180,90,color);
    }

    void Details(float height,const std::string& detail){
        if(detail=="bluetooth"){BluetoothDetails(height);return;}
        if(detail!="wifi"){OtherDetails(height,detail);return;}
        Header(L"Wi-Fi");
        const bool on=On("wifi"),available=Available("wifi"),wifiPresent=!available&&state.value("wifiAdapter",true);
        const float footer=height-92;
        float top=54;
        if(fromMenuBar){
            if(state.value("ethernet",false)){
                Text(T(L"以太网已连接",L"乙太網路已連線",L"Ethernet connected"),{20,54,332,26},13,.82f);
                top+=26;
            }
            Divider(footer-2);
            const auto shortcut=[&](float x,const char* key,const std::wstring& title){
                const bool enabled=Available(key),active=On(key);
                Text(title+(active?L" ✓":L""),{x+4,footer+2,157,38},13,enabled?.9f:.45f);
                Hit({x,footer+2,165,38},key,!active,enabled);
            };
            shortcut(16,"hotspot",T(L"移动热点",L"行動熱點",L"Mobile hotspot"));
            shortcut(191,"airplane",T(L"飞行模式",L"飛航模式",L"Airplane mode"));
            Divider(height-48);
            SettingsLink(height-44,T(L"Wi-Fi 设置…",L"Wi-Fi 設定…",L"Wi-Fi settings…"),"wifi",248);
            Text(T(L"刷新",L"重新整理",L"Refresh"),{264,height-44,88,38},13,available||wifiPresent?.9f:.4f,false,WidgetTextAlign::Right);
            Hit({264,height-44,92,38},"scan",{},available||wifiPresent);
        }else{
            Button({302,20,54,26},!available?L"—":on?T(L"开",L"開",L"On"):T(L"关",L"關",L"Off"),"wifi",!on,available);
            Button({16,footer,248,34},settingsFailed?T(L"设置未能打开，重试",L"無法開啟設定，重試",L"Couldn't open settings. Retry"):
                T(L"更多 Wi-Fi 设置",L"更多 Wi-Fi 設定",L"More Wi-Fi settings"),"settings","wifi-more");
            Button({270,footer,86,34},T(L"刷新",L"重新整理",L"Refresh"),"scan",{},available||wifiPresent);
            Button({16,height-44,165,34},T(L"移动热点",L"行動熱點",L"Mobile hotspot")+(On("hotspot")?L" ✓":L""),"hotspot",!On("hotspot"),Available("hotspot"));
            Button({191,height-44,165,34},T(L"飞行模式",L"飛航模式",L"Airplane mode")+(On("airplane")?L" ✓":L""),"airplane",!On("airplane"),Available("airplane"));
        }
        const auto rows=state.value("networks",Json::array());
        const auto wifiError=state.value("wifiListError",0u);
        const float step=fromMenuBar?42.f:48.f;
        const int total=static_cast<int>(rows.size()),visible=std::max(1,static_cast<int>((footer-top)/step));
        scroll=std::clamp(scroll,0,std::max(0,total-visible));
        std::wstring message;
        if(!fresh)message=T(L"正在读取…",L"正在讀取…",L"Loading…");
        else if(!available&&!wifiPresent)message=T(L"当前不可用",L"目前無法使用",L"Unavailable");
        else if(available&&!on)message=fromMenuBar?
            T(L"Wi-Fi 已关闭，可在设置中开启",L"Wi-Fi 已關閉，可在設定中開啟",L"Wi-Fi is off. Enable it in settings."):
            T(L"已关闭",L"已關閉",L"Off");
        else if(!state.contains("networks"))message=T(L"正在读取…",L"正在讀取…",L"Loading…");
        else if(wifiError==ERROR_ACCESS_DENIED)message=T(L"无法读取网络，请检查 Windows 位置权限或在设置中查看",L"無法讀取網路，請檢查 Windows 位置權限或在設定中查看",L"Check Windows location access or view networks in Settings");
        else if(wifiError)message=T(L"网络列表读取失败，请刷新或打开 Windows 设置",L"無法讀取網路清單，請重新整理或開啟 Windows 設定",L"Couldn't read networks. Refresh or open Windows Settings.");
        else if(rows.empty())message=T(L"未找到网络",L"找不到網路",L"No networks found");
        if(!message.empty()){
            const WidgetRect box{16,top,340,std::max(20.f,footer-top-2)};
            if(fromMenuBar)canvas->WrappedText(message,box,13,highContrast?SystemColor(COLOR_WINDOWTEXT):0xffffffu,.78f,WidgetTextWeight::Normal,WidgetTextAlign::Center);
            else Text(message,box,13,.65f,false,WidgetTextAlign::Center);
            return;
        }
        const auto join=state.value("join",Json::object());
        for(int i=0;i<visible&&i+scroll<total;++i){
            const auto& row=rows[static_cast<std::size_t>(i+scroll)];const float y=top+i*step;
            const bool connected=row.value("connected",false);
            if(!fromMenuBar)Panel({16,y,340,44},8,connected?.12f:.06f);
            const int signal=row.value("signal",0);
            if(fromMenuBar&&connected&&!highContrast)canvas->Ellipse({20,y+5,32,32},0xffffff);
            Glyph("wifi",fromMenuBar?26.f:28.f,y+(fromMenuBar?11.f:13.f),1,signal>=75?4:signal>=50?3:signal>=25?2:1,
                  fromMenuBar&&connected&&!highContrast?0x0080f9u:0xffffffffu);
            const auto name=row.value("ssid",std::string{});
            Text(Wide(name),{62,y+(fromMenuBar?1.f:2.f),fromMenuBar?187.f:196.f,22},fromMenuBar?15.f:13.f,1,!fromMenuBar);
            auto subtitle=connected?T(L"已连接",L"已連線",L"Connected"):row.value("secured",false)?T(L"安全",L"安全",L"Secured"):T(L"开放",L"開放",L"Open network");
            if(join.value("ssid",std::string{})==name){
                const auto status=join.value("status",std::string{});
                if(status=="started")subtitle=T(L"正在连接…",L"正在連線…",L"Connecting…");
                else if(status=="failed"||status=="needs-password")subtitle=T(L"连接失败，请重试",L"連線失敗，請重試",L"Could not connect. Try again.");
                else if(status=="unsupported")subtitle=T(L"请在 Windows 设置中连接",L"請在 Windows 設定中連線",L"Use Windows settings");
            }
            Text(subtitle,{62,y+(fromMenuBar?22.f:23.f),fromMenuBar?187.f:202.f,18},fromMenuBar?12.f:11.5f,fromMenuBar?.72f:.65f);
            RowAction(y,connected?T(L"断开",L"中斷連線",L"Disconnect"):T(L"连接",L"連線",L"Connect"),connected?"disconnect":"network",row,available);
        }
    }
    void ChangePage(std::string target){
        const auto now=Motion::Clock::now();
        if(fromMenuBar&&!direct){
            if(!target.empty())slidingDetail=target;
            else if(!page.empty())slidingDetail=page;
            const float destination=target.empty()?0.f:1.f;
            navigation.Retarget(destination,now,Motion::Duration(245));
            if(!Animations()||!navigation.Active(now)){
                navigation.Snap(destination);slidingDetail.clear();
            }else StartRevealClock();
        }
        if(GetCapture()==window)ReleaseCapture();
        dragging.clear();
        StopBluetooth(slidingDetail=="bluetooth"&&target.empty());
        page=std::move(target);picker.clear();scroll=0;settingsFailed=false;
        if(page=="battery")state["battery"]=EncodeBattery(cc::ReadBattery());
        pressed=focus=-1;keyboardFocus=false;pressedTarget.reset();
        // Keep current scan results visible until the outgoing page has left.
        if(!page.empty()||slidingDetail.empty())Push("view",page);
        if(page=="bluetooth")ReadBluetooth();
    }
    float ViewScale()const{return layoutScale*(page.empty()?1.f:static_cast<float>(kWidth)/372.f);}
    bool Animations()const{
        BOOL enabled=FALSE;
        return fromMenuBar&&!highContrast&&SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0)&&enabled;
    }
    void StartRevealClock(){
        if(!revealClockRunning&&window){revealClock.Start(window,kRevealFrame);revealClockRunning=true;}
    }
    void StopRevealClock(){
        if(revealClockRunning){revealClock.Pause();revealClockRunning=false;}
    }
    void AnimateTo(float target){
        const auto now=Motion::Clock::now();
        reveal.Retarget(target,now,Motion::Duration(target>0?menu_bar_motion::OpenMs:menu_bar_motion::CloseMs));
        if(!Animations()||!reveal.Active(now)){
            reveal.Snap(target);
            StopRevealClock();
        }else StartRevealClock();
    }
    void Tick(){
        if(!shown||!fromMenuBar)return;
        const auto now=Motion::Clock::now();
        if(retiring&&!reveal.Active(now)){Close();return;}
        if(!reveal.Active(now)&&!navigation.Active(now))StopRevealClock();
        if(!Render())Close();
    }
    bool Render(){
        if(!window||closing||!shown||!canvas)return false;
        const auto now=Motion::Clock::now();
        if(!navigation.Active(now)&&!slidingDetail.empty()){
            slidingDetail.clear();
            if(page.empty()){bluetoothState.clear();Push("view",page);}
        }
        if(fromMenuBar&&!retiring&&panelHeight!=PanelHeight())Place();
        RECT client{};GetClientRect(window,&client);const float width=client.right*96.f/Dpi(),height=client.bottom*96.f/Dpi();
        if(!canvas->Begin(width,height,Dpi()))return false;
        // Keep the native surface fixed. Foreground, glass, and input all use
        // the same pivot at the opener, even when clamped to a screen edge.
        if(fromMenuBar){
            const auto frame=menu_bar_motion::Sample(reveal.Value(Motion::Clock::now()));
            POINT pivot{anchor.left+(anchor.right-anchor.left)/2,anchor.bottom};
            ScreenToClient(window,&pivot);
            revealScale=frame.scale;
            revealOffset=std::clamp(pivot.x*96.f/Dpi(),0.f,width)*(1.f-revealScale);
            opacity=frame.opacity;
        }
        const bool sliding=!slidingDetail.empty();
        const float progress=sliding?navigation.Value(now):page.empty()?0.f:1.f;
        const float extent=width/layoutScale;
        // Draw both pages on the existing canvas. The device gets only the
        // visible part of each lens: negative lens origins are not valid.
        const auto position=[&](float scale,float offset){
            canvas->Scale(layoutScale*scale*revealScale);
            canvas->Offset((revealOffset/(layoutScale*revealScale)+offset)/scale,0);
        };
        hits.clear();glassLenses.clear();
        if(page.empty()||sliding){
            const float x=-progress*extent;
            position(1.f,x);Main();
            if(sliding){
                for(auto& r:glassLenses){
                    const float right=r.x+x+r.width;
                    r.x=std::max(0.f,r.x+x);r.width=right-r.x;
                    r.radius=std::min(r.radius,r.width*.5f);
                }
                glassLenses.erase(std::remove_if(glassLenses.begin(),glassLenses.end(),
                    [](const auto& r){return r.width<.01f;}),glassLenses.end());
            }
        }
        if(!page.empty()||sliding){
            constexpr float unit=static_cast<float>(kWidth)/372.f;
            const auto& detail=sliding?slidingDetail:page;
            const float x=(1-progress)*extent;
            const float h=std::min(height/layoutScale,static_cast<float>(DetailHeight(detail)))/unit;
            position(unit,x);
            const auto homeCount=glassLenses.size();
            if(highContrast)Panel({0,0,372,h},kCornerRadius);
            else if(look==Material::Acrylic)PaintAcrylic(*canvas,window,glass_scope::Dock,{0,0,372,h},kCornerRadius);
            else canvas->Rounded({0,0,372,h},kCornerRadius,UseGlass()?0x000000:0x1e1e22,UseGlass()?.004f:1.f);
            Details(h,detail);
            glassLenses.resize(homeCount);
            if(extent-x>.01f)glassLenses.push_back({x,0,extent-x,h*unit,std::min(kCornerRadius*unit,(extent-x)/2)});
        }
        if(sliding)hits.clear();else PaintKeyboardFocus();
        WidgetBitmap bitmap;if(!canvas->Finish(bitmap))return false;lastFrame=std::move(bitmap);
        if(UseGlass()){
            // The material presents glass and controls in the same frame. The
            // HWND only retains an almost transparent native input surface;
            // no provisional solid panel or separate foreground is exposed.
            inputMask.width=lastFrame.width;inputMask.height=lastFrame.height;inputMask.pixels.resize(lastFrame.pixels.size());
            for(std::size_t i=0;i<lastFrame.pixels.size();++i)inputMask.pixels[i]=(lastFrame.pixels[i]>>24)?0x01000000u:0;
            if(!surface.Present(window,inputMask))return false;
            if(++contentGeneration==0)++contentGeneration;
            if(!UpdateMaterial())return Fallback();
            return true;
        }
        return surface.Present(window,lastFrame,nullptr,static_cast<BYTE>(std::clamp(opacity,0.f,1.f)*255));
    }
    bool Fallback(){
        if(!UseGlass())return false;solidFallback=true;KillTimer(window,kMaterialStartTimer);KillTimer(window,kContactTimer);material.Detach();
        if(std::exchange(waitingForGlass,false))AnimateTo(1.f);
        return Render();
    }
    void CheckMaterial(bool expired=false){
        if(!shown||!UseGlass())return;const auto status=material.Status();
        const bool ready=status.frameReady&&status.frames;
        if(status.failed||(expired&&!ready))Fallback();
        else if(ready){
            KillTimer(window,kMaterialStartTimer);
            if(std::exchange(waitingForGlass,false)){AnimateTo(1.f);Tick();}
        }
    }
    void SetSlider(const std::string& key,float x){
        const auto value=std::clamp(static_cast<int>(std::lround((x-40)*100/208)),0,100);
        Push(key,value);Render();
    }
    void ClosePassword(){
        const auto old=passwordWindow;passwordWindow=nullptr;passwordEdit=nullptr;passwordSsid.clear();
        if(outside)outside->password=nullptr;
        if(old)SetWindowLongPtrW(old,GWLP_USERDATA,0);
        // Returning focus to the app that was active before the password
        // dialog raises WM_ACTIVATEAPP(false) for this process; that is not
        // an outside dismissal of the still-open quiet panel. Return only
        // while this dialog still owns the foreground.
        const auto restore=std::exchange(passwordRestore,static_cast<HWND>(nullptr));
        if(old&&GetForegroundWindow()==old&&restore&&IsWindow(restore)){
            quietUntil=GetTickCount64()+500;
            SetForegroundWindow(restore);
        }
        if(old){SetWindowTextW(GetDlgItem(old,1),L"");DestroyWindow(old);}
        passwordSurface.reset();if(shown&&IsWindow(window))EnableWindow(window,TRUE);
    }
    void ConnectPassword(){
        if(!passwordWindow||!passwordEdit)return;
        const auto password=Utf8(todo_ui::Text(passwordEdit));const auto ssid=passwordSsid;
        Push("connect",{{"ssid",ssid},{"password",password}});ClosePassword();
    }
    static LRESULT CALLBACK PasswordProc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){
        auto* raw=reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE){raw=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(raw));}
        if(!raw)return DefWindowProcW(hwnd,message,wp,lp);const auto self=raw->shared_from_this();
        switch(message){
        case WM_PAINT:case WM_PRINTCLIENT:{PAINTSTRUCT paint{};const auto dc=message==WM_PAINT?BeginPaint(hwnd,&paint):reinterpret_cast<HDC>(wp);RECT rect{};GetClientRect(hwnd,&rect);
            if(self->passwordSurface){self->passwordSurface->Clear(dc,rect);self->passwordSurface->Label(dc,Wide(self->passwordSsid),{20,14,280,24},DT_LEFT,16);self->passwordSurface->Label(dc,self->T(L"输入网络安全密钥",L"輸入網路安全性金鑰",L"Enter the network security key"),{20,45,280,24});}
            if(message==WM_PAINT)EndPaint(hwnd,&paint);return 0;}
        case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:return self->passwordSurface?self->passwordSurface->Color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp)):0;
        case WM_DRAWITEM:if(self->passwordSurface){const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);self->passwordSurface->Button(item,false,CLR_INVALID,item.CtlID==2?todo_ui::Surface::Appearance::Filled:todo_ui::Surface::Appearance::Plain);return TRUE;}return FALSE;
        case WM_COMMAND:if(HIWORD(wp)==BN_CLICKED)PostMessageW(hwnd,kAction,LOWORD(wp),0);return 0;
        case kAction:if(wp==2)self->ConnectPassword();else self->ClosePassword();return 0;
        case todo_ui::KeyMessage:if(wp==VK_RETURN){PostMessageW(hwnd,kAction,2,0);return 1;}if(wp==VK_ESCAPE){PostMessageW(hwnd,kAction,3,0);return 1;}
            if(wp==VK_TAB){todo_ui::Fence({self->passwordEdit,GetDlgItem(hwnd,2),GetDlgItem(hwnd,3)},reinterpret_cast<HWND>(lp),GetKeyState(VK_SHIFT)<0);return 1;}return 0;
        case WM_CLOSE:self->ClosePassword();return 0;
        case WM_ACTIVATE:if(LOWORD(wp)==WA_INACTIVE&&self->shown&&self->passwordWindow==hwnd&&reinterpret_cast<HWND>(lp)!=self->window)self->Dismiss();return 0;
        case WM_DESTROY:if(self->passwordWindow==hwnd){self->passwordWindow=nullptr;self->passwordEdit=nullptr;self->passwordSurface.reset();if(self->shown)EnableWindow(self->window,TRUE);}return 0;
        default:return DefWindowProcW(hwnd,message,wp,lp);
        }
    }
    void Password(const std::string& ssid){
        if(passwordWindow)return;passwordSsid=ssid;
        calendar::Preferences appearance;appearance.ActiveAppearance().textColor.rgb=0xffffff;passwordSurface=std::make_unique<todo_ui::Surface>(Dpi(),appearance);
        WNDCLASSEXW wc{sizeof(wc)};wc.hInstance=instance;wc.lpfnWndProc=PasswordProc;wc.lpszClassName=kPasswordClass;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){passwordSurface.reset();return;}
        RECT bounds{};GetWindowRect(window,&bounds);const auto dpi=Dpi();const int width=MulDiv(332,dpi,96),height=MulDiv(186,dpi,96);
        passwordWindow=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_CONTROLPARENT,kPasswordClass,T(L"连接 Wi-Fi",L"連線 Wi-Fi",L"Connect to Wi-Fi").c_str(),WS_POPUP|WS_CLIPCHILDREN,
            bounds.left+(bounds.right-bounds.left-width)/2,bounds.top+MulDiv(90,dpi,96),width,height,window,nullptr,instance,this);
        if(!passwordWindow){passwordSurface.reset();return;}
        if(outside)outside->password=passwordWindow;
        window_layer::Register(passwordWindow,window_layer::Kind::ExplicitTool,window);
        ConfigureRoundedWindow(passwordWindow,16.f*dpi/96.f,true);
        passwordEdit=passwordSurface->Add(passwordWindow,passwordWindow,L"EDIT",L"",1,ES_PASSWORD|ES_AUTOHSCROLL);
        SendMessageW(passwordEdit,EM_SETLIMITTEXT,63,0);
        const auto connect=passwordSurface->Add(passwordWindow,passwordWindow,L"BUTTON",T(L"连接",L"連線",L"Connect").c_str(),2,BS_OWNERDRAW);
        const auto cancel=passwordSurface->Add(passwordWindow,passwordWindow,L"BUTTON",T(L"取消",L"取消",L"Cancel").c_str(),3,BS_OWNERDRAW);
        todo_ui::Move(passwordEdit,{20,78,292,32},dpi);todo_ui::Move(connect,{224,130,88,34},dpi);todo_ui::Move(cancel,{126,130,88,34},dpi);
        EnableWindow(window,FALSE);passwordSurface->AttachOpaque(passwordWindow,16.f);
        // The quiet panel never owns the foreground. Hand it to the password
        // dialog only for typing, then give it back to whatever was active.
        const auto previous=GetForegroundWindow();
        passwordRestore=(previous&&previous!=window&&previous!=passwordWindow)?previous:nullptr;
        passwordSurface->Show(passwordEdit);
        SetForegroundWindow(passwordWindow);SetFocus(passwordEdit);
    }
    void Activate(const HitTarget& hit){
        if(!hit.enabled||!shown)return;
        const auto& key=hit.key;
        if(key=="page")ChangePage(hit.value.get<std::string>());
        else if(key=="back")ChangePage({});
        else if(key=="picker"){const auto next=hit.value.get<std::string>();picker=picker==next?"":next;pickerScroll=0;}
        else if(key.rfind("slider:",0)==0)return;
        else if(key=="settings"){
            const auto target=hit.value.get<std::string>();const auto uri=SettingsUri(target);if(!uri)return;
            const bool noWifi=(target=="wifi"||target=="wifi-more")&&fresh&&!Available("wifi")&&state.value("wifiAdapter",true)==false;
            const auto launch=openSettings?openSettings:LaunchSettings;
            bool opened=launch(window,noWifi?L"ms-settings:network-status":uri);
            if(!opened&&(target=="wifi"||target=="wifi-more")&&!noWifi)opened=launch(window,L"ms-settings:network-status");
            if(!opened)opened=launch(window,L"ms-settings:");
            if(opened){RequestClose();return;}settingsFailed=true;
        }
        else if(key=="network"){
            const auto& row=hit.value;const auto ssid=row.value("ssid",std::string{});
            if(row.value("secured",false)&&!row.value("known",false))Password(ssid);else Push("connect",{{"ssid",ssid}});
        }else {Push(key,key=="disconnect"?Json{}:hit.value);if(key=="output"||key=="display")picker.clear();}
        Render();
    }
    void StopInput(){
        StopWatchingOutside();KillTimer(window,kRefreshTimer);KillTimer(window,kContactTimer);KillTimer(window,kMaterialStartTimer);
        if(workerGeneration)worker->Unbind(std::exchange(workerGeneration,0));
        if(bluetoothGeneration)bluetoothWorker->Unbind(std::exchange(bluetoothGeneration,0));
        if(GetCapture()==window)ReleaseCapture();dragging.clear();pressedTarget.reset();
    }
    void SetRetiring(bool value){
        if(retiring==value)return;
        retiring=value;
        const auto style=GetWindowLongPtrW(window,GWL_EXSTYLE);
        constexpr LONG_PTR flags=WS_EX_TRANSPARENT|WS_EX_NOACTIVATE;
        SetWindowLongPtrW(window,GWL_EXSTYLE,value?(style|flags):((style&~WS_EX_TRANSPARENT)|WS_EX_NOACTIVATE));
    }
    void RequestClose(){
        if(!window||closing||retiring)return;
        if(!fromMenuBar||!shown||waitingForGlass||passwordWindow||!IsWindowVisible(window)){Close();return;}
        SetRetiring(true);
        StopInput();
        AnimateTo(0.f);
        Tick();
    }
    void Close(){
        if(!window||closing)return;
        shown=waitingForGlass=false;StopRevealClock();StopInput();ShowWindow(window,SW_HIDE);
        SetRetiring(false);reveal.Snap(1.f);revealScale=opacity=1.f;revealOffset=0.f;
        ClosePassword();page.clear();bluetoothState.clear();slidingDetail.clear();
        direct=false;navigation.Snap(0.f);
        material.Detach();canvas.reset();surface.Release();lastFrame={};inputMask={};hits.clear();glassLenses.clear();pending.clear();fresh=haveState;
    }
    bool Show(std::string targetPage={}){
        settingsFailed=false;
        if(!window||closing)return false;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND other, LPARAM current) -> BOOL {
            if (other == reinterpret_cast<HWND>(current) || !IsWindowVisible(other)) return TRUE;
            wchar_t name[64]{};
            if (GetClassNameW(other, name, 64) && !wcscmp(name, kClass)) SendMessageW(other, WM_CLOSE, 0, 0);
            return TRUE;
        }, reinterpret_cast<LPARAM>(window));
        const bool newDirect=fromMenuBar&&!targetPage.empty();
        const bool reversing=retiring&&page==targetPage&&direct==newDirect;
        direct=newDirect;
        SetRetiring(false);
        if(!reversing){
            solidFallback=false;page=std::move(targetPage);picker.clear();scroll=0;pressed=focus=-1;keyboardFocus=false;
            if(fromMenuBar)reveal.Snap(0.f);
            slidingDetail.clear();navigation.Snap(page.empty()?0.f:1.f);
        }
        shown=true;fresh=haveState;
        // The first frame precedes the worker's slower radio and display reads.
        if(page=="battery")state["battery"]=EncodeBattery(cc::ReadBattery());
        ReadContrast();BindWorker();if(!canvas)canvas=std::make_unique<WidgetCanvas>();
        // A cold material can take longer than an entire opening animation.
        // Start at the first composited frame or at the existing fallback.
        waitingForGlass=fromMenuBar&&!reversing&&UseGlass()&&Animations();
        if(fromMenuBar&&!waitingForGlass)AnimateTo(1.f);
        Place();
        if(!Render()){Close();return false;}
        const auto target=window;ShowWindow(target,SW_SHOWNOACTIVATE);if(closing||!IsWindow(target))return false;
        if(!shown||retiring)return true;WatchOutside();ReadState();Push("view",page);ReadBluetooth();SetTimer(target,kRefreshTimer,2000,nullptr);
        if(UseGlass()){SetTimer(target,kContactTimer,33,nullptr);if(!SetTimer(target,kMaterialStartTimer,1200,nullptr))Fallback();else CheckMaterial();}
        return true;
    }
    void Destroy(){
        auto keep=shared_from_this();if(closing)return;Close();closing=true;
        const auto old=window;window=nullptr;material.Detach();
        if(old){ForgetAcrylicWindow(old);SetWindowLongPtrW(old,GWLP_USERDATA,0);DestroyWindow(old);}
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){
        auto* raw=reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE){raw=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);raw->window=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(raw));}
        if(!raw)return DefWindowProcW(hwnd,message,wp,lp);const auto self=raw->shared_from_this();
        if(self->retiring){
            if(message==WM_NCHITTEST)return HTTRANSPARENT;
            if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATEANDEAT;
            if((message>=WM_MOUSEFIRST&&message<=WM_MOUSELAST)||message==WM_KEYDOWN)return 0;
        }
        if(self->fromMenuBar&&(!self->shown||self->waitingForGlass||self->opacity<.05f)&&
            (message==WM_LBUTTONDOWN||message==WM_LBUTTONUP||message==WM_MOUSEWHEEL))return 0;
        const auto point=[&]{
            const float scale=self->ViewScale()*self->revealScale;
            const int dpi=static_cast<int>(self->Dpi());
            return POINT{static_cast<LONG>((MulDiv(GET_X_LPARAM(lp),96,dpi)-self->revealOffset)/scale),
                         static_cast<LONG>(MulDiv(GET_Y_LPARAM(lp),96,dpi)/scale)};
        };
        switch(message){
        case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
        case WM_SHOWWINDOW:
            if(!wp&&self->fromMenuBar&&self->shown){self->Close();return 0;}
            return DefWindowProcW(hwnd,message,wp,lp);
        case WM_PAINT:{PAINTSTRUCT paint{};BeginPaint(hwnd,&paint);EndPaint(hwnd,&paint);self->Render();return 0;}
        case WM_ERASEBKGND:return 1;
        case WM_PRINTCLIENT:if(!self->lastFrame.pixels.empty()){const auto& frame=self->lastFrame;BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=static_cast<LONG>(frame.width);info.bmiHeader.biHeight=-static_cast<LONG>(frame.height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;SetDIBitsToDevice(reinterpret_cast<HDC>(wp),0,0,frame.width,frame.height,0,0,0,frame.height,frame.pixels.data(),&info,DIB_RGB_COLORS);}return 0;
        case WM_LBUTTONDOWN:{const auto p=point();self->pressed=self->HitAt(static_cast<float>(p.x),static_cast<float>(p.y));self->focus=self->pressed;self->keyboardFocus=false;
            self->pressedTarget.reset();if(self->pressed>=0){const auto hit=self->hits[static_cast<std::size_t>(self->pressed)];self->pressedTarget=hit;if(hit.enabled&&hit.key.rfind("slider:",0)==0){self->dragging=hit.key.substr(7);SetCapture(hwnd);self->SetSlider(self->dragging,static_cast<float>(p.x));}}self->Render();return 0;}
        case WM_MOUSEMOVE:if(!self->dragging.empty()){self->SetSlider(self->dragging,static_cast<float>(point().x));}return 0;
        case WM_LBUTTONUP:{if(!self->dragging.empty()){self->SetSlider(self->dragging,static_cast<float>(point().x));self->dragging.clear();ReleaseCapture();self->pressed=-1;return 0;}
            const auto p=point();const auto hit=self->HitAt(static_cast<float>(p.x),static_cast<float>(p.y));const auto previous=std::exchange(self->pressed,-1);
            if(hit>=0&&hit==previous&&self->pressedTarget){const auto action=self->hits[static_cast<std::size_t>(hit)];if(action.key==self->pressedTarget->key&&action.value==self->pressedTarget->value)self->Activate(action);}self->pressedTarget.reset();return 0;}
        case WM_CAPTURECHANGED:self->dragging.clear();self->pressed=-1;self->pressedTarget.reset();return 0;
        case WM_MOUSEWHEEL:self->keyboardFocus=false;if(!self->picker.empty()){self->pickerScroll=std::max(0,self->pickerScroll-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA);self->Render();}
            else if(!self->page.empty()){self->scroll=std::max(0,self->scroll-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA);self->focus=-1;self->Render();}return 0;
        case WM_KEYDOWN:
            if(wp==VK_TAB||wp==VK_LEFT||wp==VK_RIGHT||wp==VK_UP||wp==VK_DOWN||wp==VK_HOME||wp==VK_END||wp==VK_NEXT||wp==VK_PRIOR||wp==VK_RETURN||wp==VK_SPACE)self->keyboardFocus=true;
            if(wp==VK_ESCAPE){
                if(!self->picker.empty()){self->picker.clear();self->Render();}
                else if(!self->page.empty()&&!self->direct){self->ChangePage({});self->Render();}
                else self->RequestClose();
            }
            else if((wp==VK_NEXT||wp==VK_PRIOR)&&!self->page.empty()){
                self->scroll=std::max(0,self->scroll+(wp==VK_NEXT?3:-3));self->focus=-1;self->Render();}
            else if((wp==VK_TAB||(!self->page.empty()&&(wp==VK_UP||wp==VK_DOWN)&&
                !(self->focus>=0&&static_cast<std::size_t>(self->focus)<self->hits.size()&&self->hits[static_cast<std::size_t>(self->focus)].key.rfind("slider:",0)==0)))&&!self->hits.empty()){
                const int count=static_cast<int>(self->hits.size());const bool previous=wp==VK_UP||(wp==VK_TAB&&GetAsyncKeyState(VK_SHIFT)<0);
                for(int i=0;i<count;++i){self->focus=self->focus<0?(previous?count-1:0):(self->focus+(previous?count-1:1))%count;
                    if(self->hits[static_cast<std::size_t>(self->focus)].enabled)break;}self->Render();}
            else if((wp==VK_LEFT||wp==VK_RIGHT||wp==VK_UP||wp==VK_DOWN||wp==VK_HOME||wp==VK_END)&&self->focus>=0&&static_cast<std::size_t>(self->focus)<self->hits.size()){
                const auto hit=self->hits[static_cast<std::size_t>(self->focus)];if(hit.enabled&&hit.key.rfind("slider:",0)==0){const auto key=hit.key.substr(7);const auto info=self->Group(key=="volume"?"audio":"brightness");
                    const int current=self->Value(key,info.value(key=="volume"?"volume":"level",0)).get<int>();
                    self->Push(key,wp==VK_HOME?0:wp==VK_END?100:std::clamp(current+((wp==VK_RIGHT||wp==VK_UP)?1:-1),0,100));self->Render();}}
            else if((wp==VK_RETURN||wp==VK_SPACE)&&self->focus>=0&&static_cast<std::size_t>(self->focus)<self->hits.size()){const auto action=self->hits[static_cast<std::size_t>(self->focus)];self->Activate(action);}return 0;
        case WM_ACTIVATE:
            // Disabling the active parent before showing its password popup
            // can send WA_INACTIVE with no destination. That popup handles its
            // own focus loss and remains protected by the outside-click watch.
            if(LOWORD(wp)==WA_INACTIVE&&self->shown){const auto to=reinterpret_cast<HWND>(lp);if(!(self->passwordWindow&&(!to||to==self->passwordWindow)))self->Dismiss();}return 0;
        case WM_ACTIVATEAPP:if(!wp&&self->shown&&GetTickCount64()>=self->quietUntil)self->Dismiss();return 0;
        case kDismiss:if(self->shown&&static_cast<cc::PanelWorker::Generation>(wp)==self->workerGeneration)self->Dismiss();return 0;
        case kRevealFrame:
            self->revealClock.Consumed();
            self->Tick();
            return 0;
        case WM_TIMER:
            if(self->retiring)return 0;
            if(wp==kRefreshTimer&&self->shown)self->ReadState();
            else if(wp==kContactTimer&&self->shown){POINT cursor{};GetCursorPos(&cursor);if(cursor.x!=self->cursor.x||cursor.y!=self->cursor.y){self->cursor=cursor;if(!self->UpdateMaterial())self->Fallback();}}
            else if(wp==kMaterialStartTimer&&self->shown)self->CheckMaterial(true);return 0;
        case LumeAcrylicChangedMessage:if(self->look==Material::Acrylic)self->Render();return 0;
        case IceMaterialStatusChangedMessage:self->CheckMaterial();return 0;
        case kBluetoothState:if(self->bluetoothGeneration&&static_cast<cc::PanelWorker::Generation>(wp)==self->bluetoothGeneration){
            auto value=Json::parse(self->bluetoothWorker->Take(self->bluetoothGeneration),nullptr,false);
            if(self->shown&&self->page=="bluetooth"&&self->On("bluetooth")&&value.is_object()&&value!=self->bluetoothState){
                self->bluetoothState=std::move(value);
                self->Render();
            }}return 0;
        case kState:if(self->workerGeneration&&static_cast<cc::PanelWorker::Generation>(wp)==self->workerGeneration){auto value=Json::parse(self->worker->Take(self->workerGeneration),nullptr,false);if(value.is_object()){
            const bool changed=!self->fresh||value!=self->state||!self->pending.empty();
            self->state=std::move(value);self->fresh=self->haveState=true;self->ReadBluetooth();
            if(self->shown&&changed)self->Render();}if(!self->shown)self->worker->Unbind(std::exchange(self->workerGeneration,0));}return 0;
        case WM_DPICHANGED:case WM_DISPLAYCHANGE:self->lastFullRead=0;self->Place();if(self->shown&&!self->retiring)self->ReadState();self->Render();return 0;
        case WM_SETTINGCHANGE:case WM_SYSCOLORCHANGE:case WM_THEMECHANGED:{
            const bool contrast=self->highContrast;self->ReadContrast();
            if(self->fromMenuBar&&!self->Animations()){
                self->StopRevealClock();
                if(self->retiring){self->Close();return 0;}
                self->waitingForGlass=false;self->reveal.Snap(1.f);
                self->navigation.Snap(self->navigation.Target());
            }
            if(contrast!=self->highContrast){
                self->material.Detach();self->solidFallback=false;KillTimer(hwnd,kContactTimer);KillTimer(hwnd,kMaterialStartTimer);
                if(self->shown&&!self->retiring&&self->UseGlass()){SetTimer(hwnd,kContactTimer,33,nullptr);SetTimer(hwnd,kMaterialStartTimer,1200,nullptr);}
            }
            self->Render();return 0;}
        case WM_CLOSE:self->RequestClose();return 0;
        case WM_DESTROY:if(self->window==hwnd){self->Close();self->window=nullptr;self->closing=true;SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);}return 0;
        default:return DefWindowProcW(hwnd,message,wp,lp);
        }
    }
};

ControlCenterWindow::ControlCenterWindow()=default;
ControlCenterWindow::ControlCenterWindow(std::shared_ptr<cc::PanelWorker> worker,std::function<bool(HWND,const wchar_t*)> openSettings,std::shared_ptr<cc::PanelWorker> bluetoothWorker)
    :worker_(std::move(worker)),bluetoothWorker_(std::move(bluetoothWorker)),openSettings_(std::move(openSettings)){}
ControlCenterWindow::~ControlCenterWindow(){if(impl_)impl_->Destroy();}
void ControlCenterWindow::SetEnglish(bool value){SetLanguage(value?"en":"zh-CN");}
void ControlCenterWindow::SetLanguage(std::string_view value){
    language.store(value=="en"?Language::English:value=="zh-TW"?Language::Traditional:Language::Simplified,std::memory_order_relaxed);
}
void ControlCenterWindow::RefreshLanguage(){
    if(!impl_)return;
    if(impl_->window)SetWindowTextW(impl_->window,impl_->T(L"Lume 控制中心",L"Lume 控制中心",L"Lume control center").c_str());
    if(impl_->passwordWindow){
        SetWindowTextW(impl_->passwordWindow,impl_->T(L"连接 Wi-Fi",L"連線 Wi-Fi",L"Connect to Wi-Fi").c_str());
        SetWindowTextW(GetDlgItem(impl_->passwordWindow,2),impl_->T(L"连接",L"連線",L"Connect").c_str());
        SetWindowTextW(GetDlgItem(impl_->passwordWindow,3),impl_->T(L"取消",L"取消",L"Cancel").c_str());
        InvalidateRect(impl_->passwordWindow,nullptr,FALSE);
    }
    if(impl_->shown)impl_->Render();
}
bool ControlCenterWindow::Create(HINSTANCE instance,HWND owner,RECT anchor,Material look,bool show,dock::Edge edge,Page page,bool fromMenuBar){
    if(impl_){impl_->Destroy();impl_.reset();}
    auto state=std::make_shared<Impl>();state->instance=instance;state->owner=owner;state->anchor=anchor;state->edge=edge;state->look=look;state->worker=worker_?worker_:SharedWorker();
    state->fromMenuBar=fromMenuBar;
    state->bluetoothWorker=worker_?bluetoothWorker_:SharedBluetoothWorker();
    WNDCLASSEXW wc{sizeof(wc)};wc.hInstance=instance;wc.lpfnWndProc=Impl::Proc;wc.lpszClassName=kClass;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    state->openSettings=openSettings_;
    if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
    const auto window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_NOACTIVATE,kClass,state->T(L"Lume 控制中心",L"Lume 控制中心",L"Lume control center").c_str(),WS_POPUP,0,0,1,1,owner,nullptr,instance,state.get());
    if(!window)return false;impl_=state;window_layer::Register(window,window_layer::Kind::ExplicitTool,owner);
    ConfigureRoundedWindow(window,kCornerRadius*state->Dpi()/96.f,true);
    return !show||state->Show(PageName(page));
}
bool ControlCenterWindow::Prewarm(HINSTANCE instance,HWND owner,Material look){
    if(!IsWindow(owner))return false;
    if(!impl_||!impl_->window||impl_->owner!=owner||impl_->look!=look)if(!Create(instance,owner,{},look,false))return false;
    return impl_->Prewarm();
}
bool ControlCenterWindow::Toggle(HINSTANCE instance,HWND owner,RECT anchor,Material look,dock::Edge edge,Page page,bool fromMenuBar){
    const auto selected=PageName(page);
    if(fromMenuBar){
        if(!impl_||!impl_->window||impl_->owner!=owner||impl_->look!=look||!impl_->fromMenuBar)
            return Create(instance,owner,anchor,look,true,edge,page,true);
        if(IsOpen()&&EqualRect(&impl_->anchor,&anchor)){impl_->RequestClose();return true;}
        if(impl_->shown&&(!impl_->retiring||!EqualRect(&impl_->anchor,&anchor)))impl_->Close();
        impl_->anchor=anchor;impl_->edge=edge;
        return impl_->Show(selected);
    }
    if(IsOpen()){
        if(impl_->page==selected){Close();return true;}
        impl_->anchor=anchor;impl_->edge=edge;impl_->ChangePage(selected);impl_->Place();impl_->Render();return true;
    }
    if(GetTickCount64()-lastDismiss.load()<350)return true;
    if(impl_&&impl_->window&&impl_->owner==owner&&impl_->look==look){impl_->anchor=anchor;impl_->edge=edge;return impl_->Show(selected);}
    return Create(instance,owner,anchor,look,true,edge,page);
}
void ControlCenterWindow::Close(){if(impl_)impl_->Close();}
bool ControlCenterWindow::IsOpen()const noexcept{return impl_&&impl_->window&&impl_->shown&&!impl_->retiring;}
HWND ControlCenterWindow::Handle()const noexcept{return impl_?impl_->window:nullptr;}
} // namespace lume::platform::windows
