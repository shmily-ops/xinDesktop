#include "apps/shell/music_desktop_session.h"
#include "platform/windows/dynamic_island/netease_lyrics.h"
#include "core/calendar/calendar_preferences_codec.h"
#include "core/calendar/time_progress.h"
#include "core/weather/weather_preferences.h"
#include "core/settings/json_settings_codec.h"
#include "platform/windows/clock/clock_renderer.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "weather_fixtures.h"
#include <cmath>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace lume;
namespace win=platform::windows;
using Json=nlohmann::json;
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void Pump(unsigned milliseconds){
    const auto until=GetTickCount64()+milliseconds;
    do{
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        Sleep(1);
    }while(GetTickCount64()<until);
}
struct Files:settings::IFileStore {
    std::map<std::string,std::string> values;
    bool fail=false;
    bool Read(const std::string& path,std::string& out)const override{
        const auto it=values.find(path);if(it==values.end())return false;out=it->second;return true;
    }
    bool Exists(const std::string& path)const override{return values.count(path)!=0;}
    bool Write(const std::string& path,const std::string& text)override{if(fail)return false;values[path]=text;return true;}
    bool Rename(const std::string& from,const std::string& to)override{
        if(fail||!Exists(from))return false;values[to]=values[from];values.erase(from);return true;
    }
    bool Remove(const std::string& path)override{values.erase(path);return true;}
};
void ClockStyles(){
    settings::JsonSettingsCodec codec;settings::SettingsSnapshot settings,restored;
    for(const auto& profile:clock::DefaultProfiles())
        Check(profile.material==clock::kMaterialFrosted,"every clock defaults to frosted glass");
    const auto defaults=clock::DefaultProfiles();
    Check(defaults[clock::Index(clock::Style::DayProgress)].accent==0x009aff&&
        defaults[clock::Index(clock::Style::Orbit)].accent==0x009aff,"both progress clocks use the sampled blue");
    win::ClockRenderer renderer;
    const SYSTEMTIME now{2026,12,3,23,20,36,8,0};
    for(auto style:{clock::Style::Gradient,clock::Style::DayProgress,clock::Style::Stacked,clock::Style::Orbit,clock::Style::WeatherDial}){
        settings.clock.style=clock::StyleName(style);
        auto& profile=settings.clock.Active();
        profile.x=-420;profile.color=0xc4defa;profile.accent=0x599bff;
        std::string text;
        Check(codec.Encode(settings,text)&&codec.Decode(text,restored),"new clock profile roundtrip");
        Check(restored.clock.style==settings.clock.style&&restored.clock.Active().x==-420&&
            restored.clock.Active().accent==0x599bff,"new clock preserves position and colour");
        for(unsigned dpi:{96u,120u,192u})for(int scale:{40,100,180,300}){
            auto look=profile;look.scale=scale;
            win::ClockBitmap frame;
            Check(renderer.Render(style,look,now,dpi,frame,true)&&!frame.pixels.empty(),"new clocks render across scale and DPI");
            Check(frame.width==static_cast<unsigned>(std::lround((clock::IsCard(style)?190.:400.)*scale/100*dpi/96)),
                "new clock physical dimensions");
            Check(!renderer.Animating(),"static clock styles have no frame animation");
        }
    }
    clock::Weather reading;reading.available=true;reading.temperature=15;reading.city=L"杭州";reading.condition=L"小雨";
    auto look=clock::DefaultProfiles()[clock::Index(clock::Style::WeatherDial)];
    win::ClockBitmap before,after;
    Check(renderer.Render(clock::Style::WeatherDial,look,now,96,before),"empty weather clock");
    renderer.SetWeather(reading);
    Check(renderer.Render(clock::Style::WeatherDial,look,now,96,after)&&before.pixels!=after.pixels,"clock uses shared weather snapshot");
    for(std::size_t i=0;i<clock::kStyleCount;++i)
        Check(clock::Index(clock::ParseStyle(clock::StyleName(static_cast<clock::Style>(i))))==i,"clock slots remain stable");
    for(std::size_t i=0;i<clock::kStyleCount;++i){
        const auto style=static_cast<clock::Style>(i);
        if(clock::Retired(style))continue;
        auto p=clock::DefaultProfiles()[i];
        p.material=clock::kMaterialSolid;p.panelColor=0x28303b;
        settings.clock.style=clock::StyleName(style);settings.clock.Active()=p;
        std::string encoded;
        Check(codec.Encode(settings,encoded)&&codec.Decode(encoded,restored)&&
            restored.clock.Active().material==clock::kMaterialSolid&&restored.clock.Active().panelColor==0x28303b,
            "solid clock material and background survive restore");
        win::ClockBitmap frame;
        Check(renderer.Render(style,p,now,120,frame,true)&&frame.panel,"every visible clock supports solid material");
        const auto pixel=frame.pixels[3*frame.width+30];
        Check(pixel==0xff28303b&&frame.pixels[0]==0,"solid clock has an opaque colour and rounded transparent corners");
    }
}
void CalendarProgress(){
    calendar::CalendarPreferencesCodec codec;
    calendar::Preferences p,restored;
    for(const auto& appearance:p.appearances)
        Check(appearance.material==calendar::Material::FrostedGlass,"every calendar theme defaults to frosted glass");
    Check(p.appearances[calendar::ThemeProfileIndex(calendar::Theme::Progress)].highlightColor.rgb==0x009aff,
        "date progress uses the sampled blue");
    p.theme=calendar::Theme::Progress;p.Active()->x=-360;p.ActiveAppearance().highlightColor={0x649fff,210};
    std::string encoded;
    Check(codec.Encode(p,encoded)&&codec.Decode(encoded,restored),"progress calendar roundtrip");
    Check(restored.theme==p.theme&&restored.Active()->x==-360&&restored.HighlightColor().alpha==210,"progress calendar retains its own profile");
    auto old=Json::parse(encoded);
    old["version"]=7;old["theme"]="remaining";old["profiles"].erase("progress");
    Check(codec.Decode(old.dump(),restored)&&restored.theme==calendar::Theme::Remaining,
        "version 7 calendars restore without the new profile");
    Check(restored.profiles[calendar::ThemeProfileIndex(calendar::Theme::Progress)].width==190,"new calendar profile starts at default size");
    const auto leap=calendar::TimeProgress({2024,2,29},43200);
    Check(std::abs(leap[0]-.5)<1e-10&&std::abs(leap[1]-28.5/29)<1e-10&&std::abs(leap[2]-59.5/366)<1e-10,
        "leap day fractions");
    const auto first=calendar::TimeProgress({2027,1,1},0);
    const auto end=calendar::TimeProgress({2026,12,31},86400);
    Check(first[0]==0&&first[1]==0&&first[2]==0&&end[0]==1&&end[1]==1&&end[2]==1,"day month year boundaries");
}
void Rainfall(){
    using namespace weather_fixture;
    auto body=MetBody();
    auto sample=weather::ParseMet(body.dump(),Shanghai,"auto",Now,Now,Local);
    Check(sample&&!sample->hourly.front().precipitationAmount,"missing rainfall remains unknown");
    for(auto& row:body["properties"]["timeseries"])
        row["data"]["next_1_hours"]["details"]["precipitation_amount"]=.8;
    sample=weather::ParseMet(body.dump(),Shanghai,"auto",Now,Now,Local);
    Check(sample&&sample->hourly.size()==6&&sample->hourly.front().precipitationAmount==.8,"provider hourly rainfall parsed");
    sample->hourly[0].precipitationAmount=0;
    const auto text=weather::EncodeCache(*sample);
    const auto restored=text?weather::DecodeCache(*text,"auto",Now):std::nullopt;
    Check(restored&&restored->hourly[0].precipitationAmount==0&&restored->hourly[1].precipitationAmount==.8,"rainfall cache retains zero and nonzero amounts");
    sample->hourly[0].precipitationAmount=-1;
    Check(!weather::ValidSnapshot(*sample)&&!weather::EncodeCache(*sample),"negative rainfall rejected");
    weather::Preferences prefs,read;prefs.style=5;
    std::string settings;
    Check(weather::EncodePreferences(prefs,settings)&&weather::DecodePreferences(settings,read)&&read.style==5,"rainfall style persists");
}
void MusicPersistence(){
    Files files;
    {
        shell::MusicDesktopSession session(GetModuleHandleW(nullptr),{"music.json",true,&files},{},{});
        Check(session.Restore(),"fresh music session");
        auto result=session.HandleMessage(LR"({"version":1,"scope":"music-desktop","action":"setStyle","value":2})");
        Check(result&&Json::parse(*result).at("saved")==true,"vinyl style save");
        Check(session.HandleMessage(LR"({"version":1,"scope":"music-desktop","action":"setScale","value":180})").has_value(),"vinyl scaling");
        const auto state=Json::parse(session.State());
        Check(state.at("style")=="2"&&state.at("width")==342&&state.at("height")==342,"square vinyl geometry");
        result=session.HandleMessage(LR"({"version":1,"scope":"music-desktop","action":"setMaterial","value":"none"})");
        Check(result&&Json::parse(*result).at("saved")==true&&
            Json::parse(*result).at("material")=="none"&&
            files.values.at("music.json").find("\"material\":\"none\"")!=std::string::npos,
            "no-material is applied, reported and persisted");
        result=session.HandleMessage(LR"({"version":1,"scope":"music-desktop","action":"setMaterial","value":"frosted-glass"})");
        Check(result&&Json::parse(*result).at("material")=="frosted-glass"&&
            files.values.at("music.json").find("\"material\":\"frosted-glass\"")!=std::string::npos,
            "switching from no material to glass clears transparent");
        result=session.HandleMessage(LR"({"version":1,"scope":"music-desktop","action":"setMaterial","value":"none"})");
        Check(result&&Json::parse(*result).at("saved")==true,"no-material saved before shutdown");
        const auto previous=files.values.at("music.json");
        files.fail=true;
        result=session.HandleMessage(LR"({"version":1,"scope":"music-desktop","action":"setStyle","value":3})");
        Check(result&&!Json::parse(*result).at("saved").get<bool>()&&files.values.at("music.json")==previous,
            "failed style save preserves last committed music profile");
        files.fail=false;
        session.Shutdown();
    }
    shell::MusicDesktopSession restored(GetModuleHandleW(nullptr),{"music.json",true,&files},{},{});
    Check(restored.Restore(),"vinyl session restore");
    const auto state=Json::parse(restored.State());
    Check(state.at("style")=="2"&&state.at("width")==342&&state.at("height")==342,"vinyl style and size restored");
    Check(state.at("material")=="none","no-material restored");
    Check(restored.HandleMessage(LR"({"version":1,"scope":"music-desktop","action":"setStyle","value":3})").has_value(),"compact vinyl selection");
    const auto wide=Json::parse(restored.State());
    Check(wide.at("width")==720&&wide.at("height")==342,"mini player keeps scale and its aspect ratio");
}
music::MusicSnapshot Sample(){
    music::MusicSnapshot value;
    value.session=1;value.status=music::PlaybackStatus::Playing;value.playing=true;value.position=27;
    value.current=music::Track{"sample","Track title","Artist","Album","preview","",299};
    value.queue={*value.current,*value.current};return value;
}
constexpr const char* Cover="data:image/png;base64,"
    "iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAAEnQAABJ0Ad5mH3gAAAAxSURBVBhXFchBEQAwDMOwoAu6YjKIEPJueioJNnjBBZNii1dcfxz28A53P4Yd3nDDB+zQKPEuAbupAAAAAElFTkSuQmCC";
win::WidgetBitmap Frame(win::MusicDesktopControls& controls,int width,int height){
    win::WidgetCanvas canvas;win::WidgetBitmap frame;
    Check(canvas.Begin(static_cast<float>(width),static_cast<float>(height),96),"music canvas");
    controls.Draw(canvas,static_cast<float>(width),static_cast<float>(height));
    Check(canvas.Finish(frame),"music frame");return frame;
}
void MusicPlayback(){
    {
        auto image=std::make_shared<win::WidgetBitmap>();
        image->width=8;image->height=4;image->pixels.assign(32,0xffed5970);
        win::WidgetCanvas canvas;win::WidgetBitmap frame;
        Check(canvas.Begin(32,32,96)&&canvas.RotatedImage(image,{6,6,20,20},0,10)&&canvas.Finish(frame),"non-square record artwork");
        Check((frame.pixels[7*32+16]>>24)>200&&frame.pixels[6*32+6]==0,"record artwork fills its circular crop");
    }
    std::vector<ui::MusicAction> commands;
    win::MusicDesktopControls controls(GetModuleHandleW(nullptr),[&](const auto& command){commands.push_back(command.action);});
    auto prefs=widget::Defaults(win::MusicDesktopControls::Limits);
    prefs.width=prefs.height=190;prefs.style=2;prefs.x=prefs.y=80;prefs.placed=true;
    Check(controls.Configure(prefs),"configure square vinyl");
    auto sample=Sample();sample.current->artwork=Cover;controls.Update(sample);
    const auto silent=Frame(controls,190,190);
    Pump(80);
    Check(!controls.Handle()&&silent.pixels==Frame(controls,190,190).pixels,"offscreen playback creates no window or animation timer");
    Check(controls.Show(),"show square vinyl");Pump(40);
    const auto before=Frame(controls,190,190);
    Pump(220);
    // Ice-owned motion: the vinyl card animates even when Windows animation
    // effects are turned off (SPI_GETCLIENTAREAANIMATION == FALSE).
    Check(before.pixels!=Frame(controls,190,190).pixels,"vinyl animates regardless of the Windows animation preference");
    const auto dpi=GetDpiForWindow(controls.Handle());
    const auto click=[&](int x,int y){
        const auto point=MAKELPARAM(MulDiv(x,static_cast<int>(dpi),96),MulDiv(y,static_cast<int>(dpi),96));
        SendMessageW(controls.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,point);
        SendMessageW(controls.Handle(),WM_LBUTTONUP,0,point);
    };
    click(65,97);
    Check(!commands.empty()&&commands.back()==ui::MusicAction::Previous,"vinyl previous button controls transport");
    click(95,97);
    Check(commands.back()==ui::MusicAction::Toggle,"vinyl play button controls transport");
    click(125,97);
    Check(commands.back()==ui::MusicAction::Next,"vinyl next button controls transport");
    sample.status=music::PlaybackStatus::Paused;sample.playing=false;controls.Update(sample);
    // Pause lets the record coast down (~1.3 s) and lifts the tonearm (~0.3 s).
    Pump(1700);
    const auto paused=Frame(controls,190,190);
    Pump(300);
    Check(paused.pixels==Frame(controls,190,190).pixels,"paused vinyl spins down, lifts the arm and holds still");
    SendMessageW(controls.Handle(),WM_MOUSEMOVE,0,
        MAKELPARAM(MulDiv(50,static_cast<int>(dpi),96),MulDiv(70,static_cast<int>(dpi),96)));
    const auto hovered=Frame(controls,190,190);
    for(int left:{50,80,110}){
        unsigned changed=0;
        for(int y=82;y<112;++y)for(int x=left;x<left+30;++x)
            changed+=paused.pixels[y*190+x]!=hovered.pixels[y*190+x];
        Check(changed>12,"hover displays each of the three vinyl transport buttons");
    }
    SendMessageW(controls.Handle(),WM_MOUSELEAVE,0,0);
    controls.Update(sample,L"同步歌词第一行");
    const auto lyric=Frame(controls,190,190);
    Check(lyric.pixels!=paused.pixels,"vinyl renders the current lyric");
    controls.Update(sample,L"同步歌词第二行");
    Check(Frame(controls,190,190).pixels!=lyric.pixels,"vinyl updates the current lyric");
    controls.Update(sample);
    sample.current->id="no-cover";sample.current->artwork.clear();controls.Update(sample);
    const auto missing=Frame(controls,190,190);
    Check(missing.pixels[82*190+90]!=paused.pixels[82*190+90],"switching to a track without cover clears the old artwork");
    sample.current->id="new-cover";sample.current->artwork=Cover;controls.Update(sample);
    Check(Frame(controls,190,190).pixels[82*190+90]!=missing.pixels[82*190+90],"next track artwork is decoded and shown");
    controls.Hide();sample=Sample();controls.Update(sample);
    const auto hidden=Frame(controls,190,190);Pump(150);
    Check(hidden.pixels==Frame(controls,190,190).pixels&&!controls.Handle(),"hidden vinyl stops rotating and releases its window");
    prefs.style=3;prefs.width=400;prefs.height=190;
    Check(controls.Configure(prefs)&&controls.Show(),"show mini vinyl");
    controls.Update(sample,L"迷你播放器同步歌词");
    click(228,138);
    Check(commands.back()==ui::MusicAction::Previous,"mini previous button controls transport");
    click(285,138);
    Check(commands.back()==ui::MusicAction::Toggle,"mini play button controls transport");
    click(342,138);
    Check(commands.back()==ui::MusicAction::Next,"mini next button controls transport");
    controls.Hide();
    for(int style:{1,2,3}){
        prefs.style=style;prefs.width=win::MusicDesktopControls::StyleWidth(style);prefs.height=win::MusicDesktopControls::StyleHeight(style);
        Check(controls.Configure(prefs),"switch music style");
        Check(!Frame(controls,prefs.width,prefs.height).pixels.empty(),"all music styles render");
    }
    prefs.style=1;prefs.width=400;prefs.height=190;
    Check(controls.Configure(prefs)&&controls.Show(),"show standard music card");
    auto lyricSample=Sample();lyricSample.current->artwork=Cover;
    controls.Update(lyricSample,L"滚动歌词第一行");
    Pump(500);
    const auto firstLine=Frame(controls,400,190);
    controls.Update(lyricSample,L"滚动歌词第二行");
    Pump(120);
    const auto rolling=Frame(controls,400,190);
    Check(rolling.pixels!=firstLine.pixels,"lyric line change rolls into view");
    Pump(500);
    const auto settled=Frame(controls,400,190);
    Check(settled.pixels!=rolling.pixels,"lyric roll settles on the new line");
    Pump(200);
    Check(settled.pixels==Frame(controls,400,190).pixels,"settled music card holds still");
    controls.Hide();
    controls.Shutdown();Check(!controls.Show(),"shutdown cannot restart playback UI");
}

void LyricCuesConvert(){
    const auto cues=win::LyricCuesFromLrc("[00:01.00]First line\n[00:04.50]Second line\n[00:09.00]\n",20);
    Check(cues&&cues->size()==2,"lrc converts timed display lines");
    Check(std::abs((*cues)[0].start-1)<1e-6&&std::abs((*cues)[0].end-4.5)<1e-6,"lrc line timing");
    Check((*cues)[0].text==L"First line"&&(*cues)[1].text==L"Second line","lrc text decodes");
    Check(std::abs((*cues)[1].end-20)<1e-6,"last lrc line ends at track duration");
    const auto open=win::LyricCuesFromLrc("[00:00.00]No duration",0);
    Check(open&&open->size()==1&&std::abs((*open)[0].end-8)<1e-6,"lrc line without duration uses a bounded fallback");
    Check(win::LyricCuesFromLrc("",20)->empty(),"empty lyrics yield no cues");
    Check(win::LyricCuesFromLrc("[no timestamp]junk",20)->empty(),"untimed lyrics yield no cues");
}
}
int wmain(int argc,wchar_t** argv){
    if(argc==1){
        const auto name=L"IceWidgetStyles-"+std::to_wstring(GetCurrentProcessId());
        const auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);if(!desktop)return 2;
        auto location=L"WinSta0\\"+name;
        STARTUPINFOW startup{sizeof(startup)};startup.lpDesktop=location.data();
        PROCESS_INFORMATION child{};
        auto command=std::wstring(L"\"")+argv[0]+L"\" --isolated";
        DWORD code=1;
        if(CreateProcessW(nullptr,command.data(),nullptr,nullptr,TRUE,0,nullptr,nullptr,&startup,&child)){
            if(WaitForSingleObject(child.hProcess,60000)==WAIT_OBJECT_0)GetExitCodeProcess(child.hProcess,&code);
            else TerminateProcess(child.hProcess,1);
            CloseHandle(child.hThread);CloseHandle(child.hProcess);
        }
        CloseDesktop(desktop);return static_cast<int>(code);
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 2;
    win::window_layer::contextReader=[]{return win::window_layer::Context{};};
    int result=0;
    try{ClockStyles();CalendarProgress();Rainfall();MusicPersistence();MusicPlayback();LyricCuesConvert();}
    catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';result=1;}
    win::window_layer::contextReader={};CoUninitialize();
    if(!result)std::cout<<"PASS: new widget persistence, old calendar migration, leap dates, rainfall, native vinyl controls and animation lifecycle\n";
    return result;
}
