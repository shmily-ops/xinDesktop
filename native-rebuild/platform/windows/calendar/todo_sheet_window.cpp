#include "platform/windows/calendar/todo_sheet_window.h"
#include "core/todo/todo_sheet.h"
#include "core/todo/todo_time.h"
#include "core/todo/todo_model.h"
#include "core/ui/motion.h"
#include "platform/windows/calendar/calendar_todo_ui.h"
#include "platform/windows/calendar/calendar_todo_picker.h"
#include "platform/windows/rounded_window_surface.h"
#include "platform/windows/ui/vblank_ticker.h"
#include "platform/windows/widget_ui/ui_font.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include "platform/windows/widget_ui/IceWidgetColorPicker.h"
#include "platform/windows/widget_ui/direct_write_text.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include <commctrl.h>
#include <shellscalingapi.h>
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <cstdio>
#include <cmath>
#include <utility>
#include <map>

namespace lume::platform::windows {
namespace {
using Json = nlohmann::json;
using Motion=ui::MotionValue;
constexpr wchar_t kClass[] = L"LumeTodoSheetWindow", kBodyClass[] = L"LumeTodoSheetBody";
constexpr int kWidth=416,kHeight=534,kRow=44;
constexpr float kRadius=12.f,kMargin=24.f,kHeader=60.f,kFooter=72.f;
constexpr COLORREF kPaper=todo_ui::SheetPaper,kText=todo_ui::SheetText,kAccent=todo_ui::SheetAccent,
    kBorder=RGB(222,223,228),kDim=RGB(100,101,108),kFaint=RGB(143,145,153),kSoft=RGB(246,247,249),
    kTint=RGB(240,245,255),kPressed=RGB(229,237,255),kError=RGB(200,48,53);
enum Id { Title=101, Notes=105, SaveButton=106, CancelButton, CloseButton,
    Pending=110, Complete, AllDay, Timed, Date, Days, LessDays, MoreDays,
    Reminder, Repeat, More, StepInput, AddStep, DeleteButton, StartTime, EndTime,
    Today, Tomorrow, Weekend, Monday, Quadrant=130, ColorFirst=140, CountdownText=160, CountdownBackground=180, CountUp=182, CountDown=183, StepFirst=1000,
    ChevronDown=2000 };
constexpr std::array<const char*,6> kColorNames{"none","red","orange","yellow","green","blue"};
constexpr COLORREF kColors[]{CLR_INVALID,RGB(255,105,97),RGB(255,163,72),RGB(245,214,92),RGB(107,216,155),RGB(101,180,255)};
constexpr std::array<const char*,5> kRepeats{"none","daily","weekdays","weekly","monthly"};
constexpr std::array<int,9> kReminders{-1,0,5,10,15,30,60,1440,-2};
enum class Language { Simplified, Traditional, English };
std::atomic<Language> language{Language::Simplified};
std::atomic<unsigned long long> nextStep{0};
COLORREF Blend(COLORREF start,COLORREF end,float progress){
    const auto channel=[progress](int a,int b){return static_cast<BYTE>(std::lround(a+(b-a)*progress));};
    return RGB(channel(GetRValue(start),GetRValue(end)),channel(GetGValue(start),GetGValue(end)),channel(GetBValue(start),GetBValue(end)));
}
struct Placement {
    RECT bounds{};
    POINT origin{};
    bool above=false;
};
// Prefer a clear side of the invoking control. On a small display choose the
// least overlap, measured against the full sheet rather than a fixed width.
Placement NextTo(RECT source,RECT work,LONG width,LONG height,unsigned dpi){
    const LONG gap=todo_ui::Px(9,dpi);
    const POINT center{source.left+(source.right-source.left)/2,source.top+(source.bottom-source.top)/2};
    const LONG right=source.right+gap,left=source.left-gap-width;
    const LONG below=source.bottom+gap,above=source.top-gap-height;
    const LONG x=std::clamp(center.x-todo_ui::Px(56,dpi),work.left,work.right-width);
    const LONG y=std::clamp(center.y-todo_ui::Px(kHeader+19,dpi),work.top,work.bottom-height);
    const POINT candidates[]={{right,y},{left,y},{x,below},{x,above}};
    LONG bestOverflow=LONG_MAX;
    Placement result;
    for(const auto candidate:candidates){
        const LONG px=std::clamp(candidate.x,work.left,work.right-width);
        const LONG py=std::clamp(candidate.y,work.top,work.bottom-height);
        const LONG overflow=std::abs(px-candidate.x)*height+std::abs(py-candidate.y)*width;
        if(overflow>=bestOverflow)continue;
        bestOverflow=overflow;
        result.bounds={px,py,px+width,py+height};
        result.above=py+height<=source.top;
        result.origin={std::clamp(center.x,px,px+width),std::clamp(center.y,py,py+height)};
        if(!overflow)break;
    }
    return result;
}
SYSTEMTIME NativeDate(calendar::Date date,int hour=0,int minute=0) {
    SYSTEMTIME value{};value.wYear=static_cast<WORD>(date.year);value.wMonth=static_cast<WORD>(date.month);
    value.wDay=static_cast<WORD>(date.day);value.wHour=static_cast<WORD>(hour);value.wMinute=static_cast<WORD>(minute);return value;
}
calendar::Date ParseDate(const std::string& text) {
    calendar::Date date{};if(std::sscanf(text.c_str(),"%d-%d-%d",&date.year,&date.month,&date.day)!=3)return {};
    return calendar::IsValidDate(date)?date:calendar::Date{};
}
std::string Clock(SYSTEMTIME value) {char text[8]{};std::snprintf(text,sizeof(text),"%02u:%02u",value.wHour,value.wMinute);return text;}
RECT Pixels(CalendarRect r,unsigned dpi){return {todo_ui::Px(r.x,dpi),todo_ui::Px(r.y,dpi),todo_ui::Px(r.Right(),dpi),todo_ui::Px(r.Bottom(),dpi)};}
void Round(HDC dc,CalendarRect rect,unsigned dpi,float radius,COLORREF fill,COLORREF border=CLR_INVALID){
    const float scale=dpi/96.f,x=rect.x*scale+.5f,y=rect.y*scale+.5f,w=rect.width*scale-1,h=rect.height*scale-1;
    const float diameter=std::min({radius*2*scale,w,h});if(diameter<=0)return;
    Gdiplus::Graphics graphics(dc);graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);Gdiplus::GraphicsPath path;
    path.AddArc(x,y,diameter,diameter,180,90);path.AddArc(x+w-diameter,y,diameter,diameter,270,90);
    path.AddArc(x+w-diameter,y+h-diameter,diameter,diameter,0,90);path.AddArc(x,y+h-diameter,diameter,diameter,90,90);path.CloseFigure();
    if(fill!=CLR_INVALID){Gdiplus::SolidBrush brush(Gdiplus::Color(255,GetRValue(fill),GetGValue(fill),GetBValue(fill)));graphics.FillPath(&brush,&path);}
    if(border!=CLR_INVALID){Gdiplus::Pen pen(Gdiplus::Color(255,GetRValue(border),GetGValue(border),GetBValue(border)),scale);graphics.DrawPath(&pen,&path);}
}
void Text(HDC dc,const std::wstring& text,CalendarRect rect,unsigned dpi,float size,COLORREF color=kText,UINT flags=DT_LEFT,int weight=FW_NORMAL){
    direct_write::Style style;style.size=size*dpi/96.f;style.weight=weight;
    style.flags=flags|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX;direct_write::Draw(dc,text,Pixels(rect,dpi),color,style);
}
void Icon(HDC dc,int kind,CalendarRect rect,unsigned dpi,COLORREF color=kDim,float angle=0){
    Gdiplus::Graphics g(dc);g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);g.TranslateTransform(rect.x*dpi/96.f,rect.y*dpi/96.f);g.ScaleTransform(rect.width*dpi/1536.f,rect.height*dpi/1536.f);
    if(angle){g.TranslateTransform(8,8);g.RotateTransform(angle);g.TranslateTransform(-8,-8);}
    Gdiplus::Pen p(Gdiplus::Color(255,GetRValue(color),GetGValue(color),GetBValue(color)),1.3f);p.SetStartCap(Gdiplus::LineCapRound);p.SetEndCap(Gdiplus::LineCapRound);
    if(kind==Title){for(float row:{3.f,8.f,13.f})g.DrawLine(&p,2.f,row,14.f,row);}
    else if(kind==CloseButton){g.DrawLine(&p,4.f,4.f,12.f,12.f);g.DrawLine(&p,12.f,4.f,4.f,12.f);}
    else if(kind==Date){g.DrawRectangle(&p,3.f,4.f,10.f,10.f);g.DrawLine(&p,3.f,7.f,13.f,7.f);g.DrawLine(&p,5.f,2.f,5.f,5.f);g.DrawLine(&p,11.f,2.f,11.f,5.f);}
    else if(kind==AllDay){g.DrawEllipse(&p,5.f,5.f,6.f,6.f);for(int i=0;i<8;++i){const float a=i*3.14159265f/4;g.DrawLine(&p,8+5*std::cos(a),8+5*std::sin(a),8+7*std::cos(a),8+7*std::sin(a));}}
    else if(kind==ChevronDown){g.DrawLine(&p,3.5f,6.f,8.f,10.f);g.DrawLine(&p,8.f,10.f,12.5f,6.f);}
    else {g.DrawEllipse(&p,2.5f,2.5f,11.f,11.f);g.DrawLine(&p,8.f,5.f,8.f,8.f);g.DrawLine(&p,8.f,8.f,10.5f,9.5f);}
}
}

struct TodoSheetWindow::Impl : std::enable_shared_from_this<Impl> {
    struct Step {std::string id;bool completed=false;HWND check=nullptr,title=nullptr,remove=nullptr;Motion row,checked;};
    struct Label {std::wstring text;CalendarRect bounds;};
    HWND window=nullptr,owner=nullptr,returnFocus=nullptr,viewport=nullptr,form=nullptr;
    HINSTANCE instance=nullptr;
    unsigned dpi=96;
    float width=kWidth,height=kHeight,scroll=0,contentHeight=0,viewportHeight=0;
    bool countdown=false;
    bool countdownReminder=false;
    std::optional<CountdownAppearance> countdownAppearance,originalAppearance;
    const Language locale=language.load();
    const bool en=locale==Language::English,tw=locale==Language::Traditional;
    bool ownerWasEnabled=false,closing=false,busy=false,more=false,initializing=true,creationFailed=false;
    const todo::ILocalTimePort* time=nullptr;
    todo::Command seed;
    std::optional<todo::TaskView> existing;
    todo::Millis openedAt=0;
    Save save;
    Closed closed;
    Now nowProvider;
    Json draft,original;
    std::wstring feedback;
    std::unique_ptr<todo_ui::Surface> surface;
    ForegroundLease foreground;
    CalendarTodoPicker picker{true,en?"en":tw?"zh-TW":"zh-CN"};
    int activePicker=0;
    std::map<int,SYSTEMTIME> dates;
    std::map<int,std::vector<std::wstring>> choices;
    std::map<int,int> selections;
    std::vector<Step> steps;
    std::vector<HWND> tabs;
    std::vector<Label> labels;
    std::vector<std::pair<HWND,CalendarRect>> frames;
    CalendarRect durationFrame{},hintFrame{};
    Motion timed,completed,disclosure,stepCount,countUp,alarm;
    std::array<Motion,6> swatches;
    std::array<Motion,4> shortcuts;
    Motion::TimePoint frameTime{};
    bool timer=false,followEnd=false,placingFocus=false,layoutMoving=false,resizing=false,aboveSource=false;
    VBlankTicker formTicker;
    int quickChoice=0;

    std::wstring T(const wchar_t* zh,const wchar_t* translated,const wchar_t* traditional=nullptr)const {
        return en?translated:tw&&traditional?traditional:zh;
    }
    HWND Get(int id)const {return GetDlgItem(id==SaveButton||id==CancelButton||id==CloseButton||id==DeleteButton?window:form,id);}
    todo::Millis Current()const{return nowProvider?nowProvider():openedAt;}
    calendar::Date TodayDate()const{const auto local=time->ToLocal(Current());return local?local->date:calendar::Date{};}
    bool MakeDraft(bool timedSeed) {
        const auto today=TodayDate();auto day=today;
        if(seed.patch.schedule)if(const auto start=time->ToLocal(seed.patch.schedule->startAt))day=start->date;
        draft=existing?todo::SheetRow(*existing,*time):Json{{"id",""},{"title",""},{"notes",""},
            {"completed",false},{"color","none"},{"date",todo::SheetDate(day)},{"allDay",true},{"days",1},
            {"time","09:00"},{"end","10:00"},{"reminder",-1},{"frequency","none"},{"subtasks",Json::array()}};
        if(draft["date"]=="")draft["date"]=todo::SheetDate(day);
        if(draft["time"]=="")draft["time"]="09:00";
        if(draft["end"]=="")draft["end"]="10:00";
        if(!existing&&timedSeed){
            if(!seed.patch.schedule||!todo::ValidSchedule(*seed.patch.schedule,*time))return false;
            const auto start=time->ToLocal(seed.patch.schedule->startAt),end=time->ToLocal(seed.patch.schedule->endAt);
            if(!start||!end)return false;
            const int days=calendar::DaysSinceUnixEpoch(end->date)-calendar::DaysSinceUnixEpoch(start->date)+1;
            if(days<1||days>366)return false;
            draft["allDay"]=false;
            draft["time"]=Clock(NativeDate(start->date,start->hour,start->minute));
            draft["end"]=Clock(NativeDate(end->date,end->hour,end->minute));
            draft["days"]=days;
        }
        if(!countdown)draft["quadrant"]=existing?existing->quadrant:seed.patch.quadrant.value_or(todo::DefaultQuadrant);
        countdownReminder=countdown&&existing&&existing->reminder.kind!=todo::ReminderKind::None;
        original=draft;more=!draft["notes"].get<std::string>().empty()||!draft["subtasks"].empty();
        return true;
    }
    HWND Add(int id,const wchar_t* kind,const std::wstring& text,DWORD style=0) {
        const auto control=surface->Add(id==SaveButton||id==CancelButton||id==CloseButton||id==DeleteButton?window:form,
            window,kind,text.c_str(),id,style);
        if(control)tabs.push_back(control);else creationFailed=true;
        return control;
    }
    HWND Button(int id,const std::wstring& text){return Add(id,L"BUTTON",text,BS_OWNERDRAW);}
    void SelectorText(int id) {
        if(dates.count(id)){const auto value=dates[id];wchar_t text[64]{};
            if(id==Date)swprintf_s(text,L"%04u/%02u/%02u",value.wYear,value.wMonth,value.wDay);
            else swprintf_s(text,L"%02u:%02u",value.wHour,value.wMinute);
            SetWindowTextW(Get(id),text);
        }else if(choices.count(id)&&selections[id]>=0&&static_cast<std::size_t>(selections[id])<choices[id].size())
            SetWindowTextW(Get(id),choices[id][static_cast<std::size_t>(selections[id])].c_str());
    }
    static std::optional<calendar::Date> Shortcut(int id,calendar::Date today){
        const int weekday=calendar::Weekday(today);
        const int offset=id==Tomorrow?1:id==Weekend?(weekday==0?0:6-weekday):
            id==Monday?(weekday==0?1:8-weekday):0;
        return calendar::AddDays(today,offset);
    }
    void SyncShortcut(int preferred=0){
        if(countdown)return;
        const auto today=TodayDate();
        const auto date=dates.at(Date);
        const calendar::Date chosen{date.wYear,date.wMonth,date.wDay};
        // Weekend and tomorrow can be the same date. Keep the button actually used.
        quickChoice=preferred;
        if(!quickChoice)for(int id=Today;id<=Monday;++id){
            if(Shortcut(id,today)==chosen){quickChoice=id;break;}
        }
    }
    static LRESULT CALLBACK SelectorProc(HWND control,UINT message,WPARAM wp,LPARAM lp,UINT_PTR subclass,DWORD_PTR data) {
        auto& self=*reinterpret_cast<Impl*>(data);const auto id=GetDlgCtrlID(control);
        if(message==DTM_GETSYSTEMTIME&&self.dates.count(id)){if(lp)*reinterpret_cast<SYSTEMTIME*>(lp)=self.dates[id];return GDT_VALID;}
        if(message==DTM_SETSYSTEMTIME&&self.dates.count(id)&&wp==GDT_VALID&&lp){
            self.dates[id]=*reinterpret_cast<SYSTEMTIME*>(lp);self.SelectorText(id);
            if(id==Date&&!self.initializing){self.SyncShortcut();self.Transition();}
            return TRUE;
        }
        if(message==CB_GETCURSEL&&self.choices.count(id))return self.selections[id];
        if(message==CB_SETCURSEL&&self.choices.count(id)){if(wp>=self.choices[id].size())return CB_ERR;self.selections[id]=static_cast<int>(wp);self.SelectorText(id);return self.selections[id];}
        if(message==WM_NCDESTROY)RemoveWindowSubclass(control,SelectorProc,subclass);
        return DefSubclassProc(control,message,wp,lp);
    }
    void DateControl(int id,bool clock) {
        Button(id,L"");SetWindowSubclass(Get(id),SelectorProc,2,reinterpret_cast<DWORD_PTR>(this));
        const auto day=ParseDate(draft["date"].get<std::string>());
        int hour=0,minute=0;
        if(clock){const auto text=draft[id==StartTime?"time":"end"].get<std::string>();std::sscanf(text.c_str(),"%d:%d",&hour,&minute);}
        dates[id]=NativeDate(day,hour,minute);SelectorText(id);
    }
    void AddStepRow(const Json& item) {
        const auto index=static_cast<int>(steps.size());const int id=StepFirst+index*3;
        Step step;step.id=item["id"].get<std::string>();step.completed=item.value("completed",false);
        step.check=Button(id,step.completed?L"✓":L"○");
        step.title=Add(id+1,L"EDIT",todo_ui::Wide(item["title"].get<std::string>()),ES_AUTOHSCROLL);
        SendMessageW(step.title,EM_SETLIMITTEXT,500,0);
        step.remove=Button(id+2,L"×");steps.push_back(std::move(step));
    }
    void FooterControls() {
        Button(SaveButton,T(L"保存",L"Save",L"儲存"));Button(CancelButton,T(L"取消",L"Cancel"));
        Button(CloseButton,T(L"关闭",L"Close",L"關閉"));if(!countdown)Button(DeleteButton,T(L"删除",L"Delete",L"刪除"));
    }
    bool CreateControls() {
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_DATE_CLASSES};if(!InitCommonControlsEx(&controls))return false;
        surface=std::make_unique<todo_ui::Surface>(dpi,calendar::Preferences{},true);
        viewport=CreateWindowExW(WS_EX_CONTROLPARENT,kBodyClass,L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,
            0,0,1,1,window,nullptr,instance,this);
        form=CreateWindowExW(WS_EX_CONTROLPARENT,kBodyClass,L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,
            0,0,1,1,viewport,nullptr,instance,this);
        if(!viewport||!form)return false;
        Add(Title,L"EDIT",todo_ui::Wide(draft["title"].get<std::string>()),ES_AUTOHSCROLL);
        SendMessageW(Get(Title),EM_SETLIMITTEXT,500,0);
        const auto name=countdown?T(L"事件名称",L"Event name",L"事件名稱"):T(L"任务名称",L"Task name",L"任務名稱");
        SendMessageW(Get(Title),EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(name.c_str()));
        if(countdown){
            Button(CountUp,T(L"正数日",L"Count up",L"正數日"));Button(CountDown,T(L"倒数日",L"Countdown",L"倒數日"));
            DateControl(Date,false);
            Button(Reminder,T(L"提醒",L"Reminder"));
            if(countdownAppearance){
                if(!countdownAppearance->singleColor)Button(CountdownText,T(L"字体颜色",L"Text color",L"字體顏色"));
                Button(CountdownBackground,countdownAppearance->singleColor?T(L"颜色",L"Color",L"顏色"):T(L"背景颜色",L"Background color",L"背景顏色"));
            }
            FooterControls();
            return !creationFailed;
        }
        const std::wstring colors[]{T(L"无",L"None",L"無"),T(L"红色",L"Red",L"紅色"),T(L"橙色",L"Orange"),
            T(L"黄色",L"Yellow",L"黃色"),T(L"绿色",L"Green",L"綠色"),T(L"蓝色",L"Blue",L"藍色")};
        for(int i=0;i<6;++i)Button(ColorFirst+i,colors[i]);
        Button(Pending,T(L"待办",L"To do",L"待辦"));Button(Complete,T(L"已完成",L"Done"));
        Button(AllDay,T(L"全天",L"All day"));Button(Timed,T(L"指定时间",L"At a time",L"指定時間"));
        DateControl(Date,false);
        Button(LessDays,L"−");
        Add(Days,L"EDIT",std::to_wstring(draft["days"].get<int>()),ES_NUMBER|ES_CENTER);SendMessageW(Get(Days),EM_SETLIMITTEXT,3,0);
        Button(MoreDays,L"+");
        Button(Today,T(L"今天",L"Today"));Button(Tomorrow,T(L"明天",L"Tomorrow"));
        Button(Weekend,T(L"本周末",L"Weekend",L"本週末"));Button(Monday,T(L"下周一",L"Monday",L"下週一"));
        DateControl(StartTime,true);DateControl(EndTime,true);
        Button(Reminder,L"");SetWindowSubclass(Get(Reminder),SelectorProc,2,reinterpret_cast<DWORD_PTR>(this));
        const wchar_t* remindersZh[]{L"不提醒",L"开始时",L"提前 5 分钟",L"提前 10 分钟",L"提前 15 分钟",L"提前 30 分钟",L"提前 1 小时",L"提前 1 天",L"保留原提醒"};
        const wchar_t* remindersTw[]{L"不提醒",L"開始時",L"提前 5 分鐘",L"提前 10 分鐘",L"提前 15 分鐘",L"提前 30 分鐘",L"提前 1 小時",L"提前 1 天",L"保留原提醒"};
        const wchar_t* remindersEn[]{L"None",L"At start",L"5 minutes before",L"10 minutes before",L"15 minutes before",L"30 minutes before",L"1 hour before",L"1 day before",L"Keep reminder"};
        const auto reminder=draft["reminder"].get<int>();
        selections[Reminder]=-1;
        for(int i=0;i<9;++i){choices[Reminder].push_back(T(remindersZh[i],remindersEn[i],remindersTw[i]));if(kReminders[i]==reminder)selections[Reminder]=i;}
        if(selections[Reminder]<0){
            const auto text=en?std::to_wstring(reminder)+L" minutes before":L"提前 "+std::to_wstring(reminder)+(tw?L" 分鐘":L" 分钟");
            choices[Reminder].push_back(text);selections[Reminder]=9;
        }
        Button(Repeat,L"");SetWindowSubclass(Get(Repeat),SelectorProc,2,reinterpret_cast<DWORD_PTR>(this));
        choices[Repeat]={T(L"不重复",L"Never",L"不重複"),T(L"每天",L"Every day"),T(L"工作日",L"Weekdays"),
            T(L"每周",L"Every week",L"每週"),T(L"每月",L"Every month")};
        for(int i=0;i<5;++i)if(draft["frequency"]==kRepeats[i])selections[Repeat]=i;
        Button(Quadrant,L"");SetWindowSubclass(Get(Quadrant),SelectorProc,2,reinterpret_cast<DWORD_PTR>(this));
        choices[Quadrant]={T(L"高",L"High"),T(L"中",L"Medium"),T(L"低",L"Low"),T(L"无",L"None",L"無")};
        selections[Quadrant]=draft["quadrant"].get<int>()-1;
        SelectorText(Reminder);SelectorText(Repeat);SelectorText(Quadrant);
        Button(More,T(L"更多选项 · 子任务与备注",L"More options · sub-steps and notes",L"更多選項 · 子任務與備註"));
        for(const auto& step:draft["subtasks"])AddStepRow(step);
        Add(StepInput,L"EDIT",L"",ES_AUTOHSCROLL);SendMessageW(Get(StepInput),EM_SETLIMITTEXT,500,0);
        const auto stepHint=T(L"添加子任务，按回车确认",L"Add a sub-step, then press Enter",L"新增子任務，按 Enter 確認");
        SendMessageW(Get(StepInput),EM_SETCUEBANNER,FALSE,reinterpret_cast<LPARAM>(stepHint.c_str()));
        Button(AddStep,T(L"添加",L"Add",L"新增"));
        Add(Notes,L"EDIT",todo_ui::Wide(draft["notes"].get<std::string>()),ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL);
        SendMessageW(Get(Notes),EM_SETLIMITTEXT,10000,0);
        FooterControls();
        return !creationFailed&&std::all_of(tabs.begin(),tabs.end(),[](HWND control){return IsWindow(control)!=FALSE;});
    }
    void Move(HWND control,CalendarRect rect,bool visible=true) {
        if(!control)return;
        const bool shown=(GetWindowLongPtrW(control,GWL_STYLE)&WS_VISIBLE)!=0;
        if(!visible){if(shown)ShowWindow(control,SW_HIDE);return;}
        const int x=todo_ui::Px(rect.x,dpi),y=todo_ui::Px(rect.y,dpi);
        const int w=todo_ui::Px(rect.width,dpi),h=todo_ui::Px(rect.height,dpi);
        RECT old{};GetWindowRect(control,&old);MapWindowPoints(nullptr,GetParent(control),reinterpret_cast<POINT*>(&old),2);
        if(!shown||old.left!=x||old.top!=y||old.right-old.left!=w||old.bottom-old.top!=h){
            SetWindowPos(control,nullptr,x,y,w,h,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW|SWP_NOREDRAW);
        }
    }
    int PreferredHeight()const {
        if(countdown)return 324+(countdownAppearance?(countdownAppearance->singleColor?kRow:2*kRow):0);
        return kHeight+(existing?kRow:0)+(draft["allDay"].get<bool>()?0:kRow);
    }
    void FitSchedule(){
        RECT bounds{};MONITORINFO monitor{sizeof(monitor)};
        if(!GetWindowRect(window,&bounds)||!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))return;
        const auto area=monitor.rcWork;
        const float target=kHeight+(existing?kRow:0)+kRow*timed.Value(frameTime);
        const int next=std::min(todo_ui::Px(target,dpi),static_cast<int>(area.bottom-area.top)-todo_ui::Px(32,dpi));
        if(next<=0||bounds.bottom-bounds.top==next)return;
        const auto top=std::clamp(aboveSource?bounds.bottom-next:bounds.top,area.top,area.bottom-next);
        SetWindowPos(window,nullptr,bounds.left,top,bounds.right-bounds.left,next,SWP_NOACTIVATE|SWP_NOZORDER);
        ConfigureRoundedWindow(window,kRadius*dpi/96.f,true);
    }
    // Keep the native controls and their hit rectangles on the same sampled
    // frame as the labels. No periodic timer survives a finished transition.
    void SampleMotion(){
        frameTime=Motion::Clock::now();
        const auto active=[&](const Motion& value){return value.Active(frameTime);};
        bool moving=active(timed)||active(disclosure)||active(stepCount);
        bool painting=active(completed)||active(countUp)||active(alarm)||
            std::any_of(swatches.begin(),swatches.end(),active)||std::any_of(shortcuts.begin(),shortcuts.end(),active);
        for(const auto& step:steps){
            moving|=active(step.row);
            painting|=active(step.checked);
        }
        if(resizing){FitSchedule();resizing=active(timed);}
        if(layoutMoving||moving){
            Layout();
            layoutMoving=moving;
            if(!moving)followEnd=false;
        }
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        surface->Refresh();
        if(!moving&&!painting&&timer){formTicker.Pause();timer=false;}
        else if((moving||painting)&&!timer){
            timer=formTicker.Run(window,[this]{if(!closing)SampleMotion();});
            if(!timer)Transition(false);
        }
    }
    void Transition(bool animate=true){
        if(!window||closing||!surface)return;
        BOOL enabled=TRUE;
        if(animate)SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0);
        const auto now=Motion::Clock::now();
        const auto target=[&](Motion& value,float next,int ms=155){
            value.Retarget(next,now,Motion::Duration(animate&&enabled?ms:0));
        };
        if(countdown){
            target(countUp,countdownAppearance&&countdownAppearance->countUp?1.f:0.f);
            target(alarm,countdownReminder?1.f:0.f);
        }else{
            target(timed,draft["allDay"].get<bool>()?0.f:1.f,190);
            target(completed,draft["completed"].get<bool>()?1.f:0.f);
            target(disclosure,more?1.f:0.f,210);
            target(stepCount,static_cast<float>(steps.size()),180);
            for(std::size_t i=0;i<steps.size();++i){
                target(steps[i].row,static_cast<float>(i),180);
                target(steps[i].checked,steps[i].completed?1.f:0.f);
            }
            for(std::size_t i=0;i<swatches.size();++i)target(swatches[i],draft["color"]==kColorNames[i]?1.f:0.f);
            for(std::size_t i=0;i<shortcuts.size();++i)target(shortcuts[i],quickChoice==Today+static_cast<int>(i)?1.f:0.f);
        }
        SampleMotion();
    }
    void FocusEntry(){
        placingFocus=true;
        SetFocus(Get(StepInput));
        placingFocus=false;
    }
    void Layout() {
        if(!form||!surface)return;
        RECT client{};GetClientRect(window,&client);width=client.right*96.f/dpi;height=client.bottom*96.f/dpi;
        const float inner=std::max(160.f,width-2*kMargin);
        const float left=countdown?inner*.46f:std::min(108.f,inner*.30f);
        const float field=inner-left,half=(field-8)/2;
        viewportHeight=std::max(40.f,height-kHeader-kFooter);labels.clear();frames.clear();
        Move(viewport,{kMargin,kHeader,inner,viewportHeight});
        float y=0;
        const auto edit=[&](int id,CalendarRect rect,bool visible=true){
            const float inset=id==Title?32.f:10.f;
            Move(Get(id),{rect.x+inset,rect.y+7,rect.width-inset-10,rect.height-14},visible);
            if(visible)frames.emplace_back(Get(id),rect);
        };
        const auto label=[&](const std::wstring& text){labels.push_back({text,{0,y,left-6,34}});};
        const auto row=[&](int id,const std::wstring& text){
            label(text);Move(Get(id),{left,y,field,34});y+=kRow;
        };
        const auto pair=[&](int a,int b){
            Move(Get(a),{left,y,half,34});Move(Get(b),{left+half+8,y,half,34});y+=kRow;
        };
        edit(Title,{0,y,inner,38});y+=50;
        if(countdown){
            Move(Get(CountUp),{0,y,inner/2-4,34});Move(Get(CountDown),{inner/2+4,y,inner/2-4,34});y+=kRow;
            row(Date,countdownAppearance&&countdownAppearance->countUp?T(L"起始日",L"Start date"):T(L"目标日",L"Target date",L"目標日"));
            Move(Get(Reminder),{0,y,inner,34});y+=kRow;
            if(countdownAppearance){
                if(!countdownAppearance->singleColor)row(CountdownText,T(L"字体颜色",L"Text color",L"字體顏色"));
                row(CountdownBackground,countdownAppearance->singleColor?T(L"颜色",L"Color",L"顏色"):T(L"背景颜色",L"Background color",L"背景顏色"));
            }
        }else{
            label(T(L"颜色标签",L"Color label",L"顏色標籤"));
            const float swatch=std::min(31.f,field/6);
            for(int i=0;i<6;++i)Move(Get(ColorFirst+i),{left-3+i*swatch,y,swatch,34});
            y+=40;
            if(existing){label(T(L"状态",L"Status",L"狀態"));pair(Pending,Complete);}
            else {ShowWindow(Get(Pending),SW_HIDE);ShowWindow(Get(Complete),SW_HIDE);}
            label(T(L"排期",L"Schedule"));pair(AllDay,Timed);
            label(T(L"日期与天数",L"Date / days",L"日期與天數"));
            Move(Get(Date),{left,y,half,34});durationFrame={left+half+8,y,half,34};
            Move(Get(LessDays),{durationFrame.x+3,y+3,25,28});
            Move(Get(Days),{durationFrame.x+28,y+6,std::max(24.f,half-86),22});
            Move(Get(MoreDays),{inner-28,y+3,25,28});y+=40;
            const float quick=(field-12)/4;
            for(int i=0;i<4;++i)Move(Get(Today+i),{left+i*(quick+4),y,quick,26});
            y+=34;
            const float opening=timed.Value(frameTime);
            const float clockHeight=34*opening;
            const bool showClocks=clockHeight>=2;
            if(showClocks)labels.push_back({T(L"开始与结束",L"Start / end",L"開始與結束"),{0,y,left-6,clockHeight}});
            Move(Get(StartTime),{left,y,half,clockHeight},showClocks);
            Move(Get(EndTime),{left+half+8,y,half,clockHeight},showClocks);
            y+=kRow*opening;
            hintFrame={left,y-3,field,20};y+=28;
            row(Reminder,T(L"提醒",L"Reminder"));
            row(Repeat,T(L"重复",L"Repeat",L"重複"));
            row(Quadrant,T(L"优先级",L"Priority",L"優先級"));
            Move(Get(More),{0,y,inner,34});y+=34;
            const float detailsTop=y,reveal=disclosure.Value(frameTime);
            const bool details=more||reveal>0;
            if(details){label(T(L"子任务",L"Sub-steps",L"子任務"));y+=34;}
            const float rowsEnd=y+42*stepCount.Value(frameTime);
            for(auto& step:steps){
                const float top=y+42*step.row.Value(frameTime);
                const float size=std::min(34.f,rowsEnd-top-4.f);
                const bool visible=details&&size>=16;
                Move(step.check,{0,top,28,size},visible);
                edit(GetDlgCtrlID(step.title),{34,top,inner-68,size},visible);
                Move(step.remove,{inner-28,top,28,size},visible);
            }
            y=rowsEnd;
            edit(StepInput,{0,y,inner-72,34},details);Move(Get(AddStep),{inner-64,y,64,34},details);
            if(details){y+=38;label(T(L"备注",L"Notes",L"備註"));y+=34;}
            edit(Notes,{0,y,inner,86},details);
            y=detailsTop+reveal*(y+90-detailsTop);
        }
        contentHeight=y;
        const float maxScroll=std::max(0.f,contentHeight-viewportHeight);
        scroll=followEnd?maxScroll:std::clamp(scroll,0.f,maxScroll);
        Move(form,{0,-scroll,inner,contentHeight});
        Move(Get(CloseButton),{4,4,28,28});
        if(!countdown)Move(Get(DeleteButton),{kMargin-8,height-50,64,32},existing.has_value());
        const float button=std::min(84.f,(inner-76)/2);
        Move(Get(CancelButton),{width-kMargin-2*button-8,height-50,button,32});
        Move(Get(SaveButton),{width-kMargin-button,height-50,button,32});
        InvalidateRect(window,nullptr,FALSE);InvalidateRect(form,nullptr,FALSE);UpdateSave();
    }
    void Scroll(float value) {
        followEnd=false;
        scroll=std::clamp(value,0.f,std::max(0.f,contentHeight-viewportHeight));
        todo_ui::Move(form,{0,-scroll,width-2*kMargin,contentHeight},dpi);
        InvalidateRect(viewport,nullptr,FALSE);InvalidateRect(window,nullptr,FALSE);surface->Refresh();
    }
    void Focus(HWND control) {
        if(placingFocus||!IsChild(form,control))return;
        followEnd=false;
        if(more&&disclosure.Active(Motion::Clock::now())&&(control==Get(StepInput)||control==Get(Notes)||
           control==Get(AddStep)||GetDlgCtrlID(control)>=StepFirst)){
            disclosure.Snap(1.f);
            Layout();
        }
        InvalidateRect(form,nullptr,FALSE);
        RECT rect{};GetWindowRect(control,&rect);MapWindowPoints(nullptr,form,reinterpret_cast<POINT*>(&rect),2);
        float top=rect.top*96.f/dpi,bottom=rect.bottom*96.f/dpi;
        // The native EDIT excludes its rounded frame. Keep the entire frame
        // in view when tabbing into the last note or back to the title.
        for(const auto& [field,frame]:frames)if(field==control){
            top=frame.y;bottom=frame.Bottom()+4;break;
        }
        if(top<scroll)Scroll(top);else if(bottom>scroll+viewportHeight)Scroll(bottom-viewportHeight);
    }
    void UpdateSave(){if(Get(SaveButton))EnableWindow(Get(SaveButton),!busy&&(countdown||!todo::Trim(todo_ui::Utf8(todo_ui::Text(Get(Title)))).empty()));}
    Json Fields() {
        Json fields=draft;fields["title"]=todo_ui::Utf8(todo_ui::Text(Get(Title)));SYSTEMTIME date{},start{},end{};
        if(SendMessageW(Get(Date),DTM_GETSYSTEMTIME,0,reinterpret_cast<LPARAM>(&date))!=GDT_VALID)return {};
        fields["date"]=todo::SheetDate({date.wYear,date.wMonth,date.wDay});
        if(countdown){
            fields["reminder"]=countdownReminder?0:-1;
            return fields;
        }
        fields["notes"]=todo_ui::Utf8(todo_ui::Text(Get(Notes)));
        fields["quadrant"]=selections.at(Quadrant)+1;
        int days=0;if(!todo_ui::Number(Get(Days),1,366,days))return {};
        fields["days"]=days;
        SendMessageW(Get(StartTime),DTM_GETSYSTEMTIME,0,reinterpret_cast<LPARAM>(&start));
        SendMessageW(Get(EndTime),DTM_GETSYSTEMTIME,0,reinterpret_cast<LPARAM>(&end));
        fields["time"]=Clock(start);fields["end"]=Clock(end);
        const auto reminder=SendMessageW(Get(Reminder),CB_GETCURSEL,0,0),repeat=SendMessageW(Get(Repeat),CB_GETCURSEL,0,0);
        if(reminder>=0&&reminder<9)fields["reminder"]=kReminders[static_cast<std::size_t>(reminder)];
        if(repeat>=0&&repeat<5)fields["frequency"]=kRepeats[static_cast<std::size_t>(repeat)];
        fields["subtasks"]=Json::array();
        for(const auto& step:steps)fields["subtasks"].push_back({{"id",step.id},{"title",todo_ui::Utf8(todo_ui::Text(step.title))},{"completed",step.completed}});
        return fields;
    }
    void Result(const std::string& error) {
        busy=false;feedback=error=="invalid-time"?T(L"请检查日期和时间。",L"Check the dates and times.",L"請檢查日期和時間。"):
            error=="limit"?T(L"待办或子任务数量已达上限。",L"The task or sub-step limit was reached.",L"待辦或子任務數量已達上限。"):
            error=="invalid-task"||error=="invalid"?T(L"请检查任务名称和子任务。",L"Enter a task name and valid sub-steps.",L"請檢查任務名稱和子任務。"):
            T(L"暂时无法保存，请稍后再试。",L"Could not save. Try again.",L"暫時無法儲存，請稍後再試。");
        UpdateSave();if(window)InvalidateRect(window,nullptr,FALSE);
    }
    void SaveCommands(const Json& commands) {
        if(busy||!save||!commands.is_array()||commands.empty()||commands.size()>4)return Result("invalid");
        busy=true;
        const auto operation=save;
        for(const auto& item:commands){
            if(!item.is_object()||!item.contains("action")||!item["action"].is_string()||!item.contains("fields")||!item["fields"].is_object())return Result("invalid");
            const auto action=item["action"].get<std::string>();const auto& fields=item["fields"];
            todo::Command command;command.scope=seed.scope;
            if(action=="add"){
                if(existing)return Result("invalid");command.type=todo::CommandType::Add;
                const auto error=todo::ReadSheetPatch(fields,nullptr,true,*time,Current(),command.patch);if(!error.empty())return Result(error);
            }else{
                if(!existing||fields.value("id",std::string{})!=existing->id)return Result("invalid");command.id=existing->id;
                if(action=="update"){command.type=todo::CommandType::Update;const auto error=todo::ReadSheetPatch(fields,&*existing,false,*time,Current(),command.patch);if(!error.empty())return Result(error);}
                else if(action=="complete")command.type=todo::CommandType::Complete;
                else if(action=="restore")command.type=todo::CommandType::Restore;
                else return Result("invalid");
            }
            if(!countdown&&(action=="add"||action=="update")){
                const auto value=fields.find("quadrant");
                if(value!=fields.end()){
                    // Validate before narrowing: unsigned JSON values may exceed INT_MAX.
                    if(!value->is_number_integer()||*value<1||*value>4)return Result("invalid");
                    command.patch.quadrant=value->get<int>();
                }else if(action=="add")command.patch.quadrant=seed.patch.quadrant;
            }
            const auto result=operation(command);if(closing||!window)return;
            if(!result.ok)return Result(todo::SheetErrorName(result.error));
        }
        busy=false;Close(true);
    }
    void Submit() {
        if(busy||!window)return;
        if(!countdown&&!todo::Trim(todo_ui::Utf8(todo_ui::Text(Get(StepInput)))).empty())NewStep();
        const auto fields=Fields();if(!fields.is_object())return Result("invalid-time");
        Json patch=Json::object();
        for(const auto* key:{"title","notes","color","frequency","subtasks"})
            if(!existing||fields[key]!=original[key])patch[key]=fields[key];
        if(!countdown&&(!existing||fields["quadrant"]!=original["quadrant"]))patch["quadrant"]=fields["quadrant"];
        if(countdownAppearance&&originalAppearance&&
            (countdownAppearance->textColor!=originalAppearance->textColor||
             countdownAppearance->backgroundColor!=originalAppearance->backgroundColor||
             countdownAppearance->textAlpha!=originalAppearance->textAlpha||
             countdownAppearance->backgroundAlpha!=originalAppearance->backgroundAlpha||
             countdownAppearance->countUp!=originalAppearance->countUp))patch["title"]=fields["title"];
        if((!existing||fields["reminder"]!=original["reminder"])&&fields["reminder"]!=-2)patch["reminder"]=fields["reminder"];
        bool moved=!existing;
        for(const auto* key:{"date","allDay","days"})moved=moved||fields[key]!=original[key];
        if(!fields["allDay"].get<bool>())for(const auto* key:{"time","end"})moved=moved||fields[key]!=original[key];
        if(moved){for(const auto* key:{"date","allDay","days"})patch[key]=fields[key];
            if(!fields["allDay"].get<bool>())for(const auto* key:{"time","end"})patch[key]=fields[key];}
        Json commands=Json::array();
        if(!existing)commands.push_back({{"action","add"},{"fields",std::move(patch)}});
        else{
            if(!patch.empty()){patch["id"]=existing->id;commands.push_back({{"action","update"},{"fields",std::move(patch)}});}
            if(fields["completed"]!=original["completed"])commands.push_back({{"action",fields["completed"].get<bool>()?"complete":"restore"},{"fields",{{"id",existing->id}}}});
        }
        if(commands.empty())Close(true);else SaveCommands(commands);
    }
    void Delete() {
        if(busy||!save||!existing)return;
        todo::Command command;command.scope=seed.scope;command.id=existing->id;command.type=todo::CommandType::Delete;
        busy=true;const auto operation=save;const auto result=operation(command);if(closing||!window)return;
        if(!result.ok)return Result(todo::SheetErrorName(result.error));busy=false;Close(true);
    }
    void NewStep() {
        const auto title=todo::Trim(todo_ui::Utf8(todo_ui::Text(Get(StepInput))));if(title.empty())return;
        if(steps.size()>=100)return Result("limit");
        AddStepRow({{"id","s"+std::to_string(GetTickCount64())+"-"+std::to_string(++nextStep)},{"title",title},{"completed",false}});
        SetWindowTextW(Get(StepInput),L"");followEnd=true;layoutMoving=true;Transition();FocusEntry();
    }
    void Action(int id) {
        if(busy||closing)return;
        if(id==SaveButton)return Submit();if(id==DeleteButton)return Delete();
        if(id==CancelButton||id==CloseButton)return Close(true);
        if(countdownAppearance&&(id==CountUp||id==CountDown)){countdownAppearance->countUp=id==CountUp;Layout();Transition();return;}
        if(countdown&&id==Reminder){countdownReminder=!countdownReminder;Transition();return;}
        if(countdownAppearance&&(id==CountdownText||id==CountdownBackground)){
            picker.Close(false);
            const bool textColor=id==CountdownText;
            auto& rgb=textColor?countdownAppearance->textColor:countdownAppearance->backgroundColor;
            auto& alpha=textColor?countdownAppearance->textAlpha:countdownAppearance->backgroundAlpha;
            IceWidgetColor color{static_cast<BYTE>(rgb>>16),static_cast<BYTE>(rgb>>8),static_cast<BYTE>(rgb),static_cast<BYTE>(alpha)};
            const auto defaultColor=textColor?RGB(38,38,38):countdownAppearance->singleColor?RGB(130,100,165):RGB(33,131,192);
            if(IceWidgetColorPicker::Show(window,color,defaultColor)&&!closing&&window){
                rgb=(color.red<<16)|(color.green<<8)|color.blue;alpha=color.alpha;
                InvalidateRect(Get(id),nullptr,FALSE);
            }
            return;
        }
        if(dates.count(id)||choices.count(id)){
            // Anchor popups to the final control rectangle even during a
            // schedule expansion. The editor underneath must not slide away.
            if(layoutMoving){followEnd=false;Transition(false);Focus(Get(id));}
            const bool samePicker=picker.IsOpen()&&activePicker==id;
            picker.Close(false);
            if(samePicker)return;
            activePicker=id;
            MONITORINFO monitor{sizeof(monitor)};if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))return;
            const auto weak=weak_from_this();calendar::Preferences appearance;appearance.ActiveAppearance().material=calendar::Material::Solid;
            if(choices.count(id))picker.OpenChoice(instance,window,Get(id),monitor.rcWork,dpi,appearance,choices[id],selections[id],[weak,id](int choice){if(const auto self=weak.lock();self&&!self->closing){self->selections[id]=choice;self->SelectorText(id);}});
            else{const auto value=dates[id];const todo::LocalDateTime initial{{value.wYear,value.wMonth,value.wDay},value.wHour,value.wMinute};
                picker.OpenDate(instance,window,Get(id),monitor.rcWork,dpi,appearance,initial,time->ToLocal(Current()).value_or(initial),
                    [weak,id](todo::LocalDateTime selected){
                        if(const auto self=weak.lock();self&&!self->closing){
                            auto date=NativeDate(selected.date,selected.hour,selected.minute);
                            SendMessageW(self->Get(id),DTM_SETSYSTEMTIME,GDT_VALID,reinterpret_cast<LPARAM>(&date));
                            InvalidateRect(self->form,nullptr,FALSE);return true;
                        }
                        return false;
                    });}
            return;
        }
        if(id==Pending||id==Complete){draft["completed"]=id==Complete;Transition();}
        else if(id==AllDay||id==Timed){
            if(draft["allDay"]==(id==AllDay))return;
            draft["allDay"]=id==AllDay;
            for(const int field:{StartTime,EndTime})EnableWindow(Get(field),id==Timed);
            resizing=layoutMoving=true;Transition();
        }
        else if(id>=ColorFirst&&id<ColorFirst+6){draft["color"]=kColorNames[static_cast<std::size_t>(id-ColorFirst)];Transition();}
        else if(id==More){
            more=!more;
            if(!more)SetFocus(Get(More));
            for(const auto field:tabs){
                const auto key=GetDlgCtrlID(field);
                if(key>=StepFirst||key==Notes||key==StepInput||key==AddStep)EnableWindow(field,more);
            }
            layoutMoving=true;followEnd=more;Transition();if(more)FocusEntry();
        }
        else if(id==AddStep)return NewStep();
        else if(id==LessDays||id==MoreDays){int days=1;todo_ui::Number(Get(Days),1,366,days);SetWindowTextW(Get(Days),std::to_wstring(std::clamp(days+(id==MoreDays?1:-1),1,366)).c_str());}
        else if(id>=Today&&id<=Monday){
            if(const auto chosen=Shortcut(id,TodayDate())){
                dates[Date]=NativeDate(*chosen);SelectorText(Date);SyncShortcut(id);Transition();
            }
        }
        else if(id>=StepFirst){const auto index=static_cast<std::size_t>((id-StepFirst)/3);if(index>=steps.size())return;
            if((id-StepFirst)%3==0){steps[index].completed=!steps[index].completed;SetWindowTextW(steps[index].check,steps[index].completed?L"✓":L"○");Transition();}
            else if((id-StepFirst)%3==2){
                auto& step=steps[index];for(const auto control:{step.check,step.title,step.remove}){tabs.erase(std::remove(tabs.begin(),tabs.end(),control),tabs.end());DestroyWindow(control);}
                steps.erase(steps.begin()+static_cast<std::ptrdiff_t>(index));
                for(std::size_t i=index;i<steps.size();++i){const auto base=StepFirst+static_cast<int>(i)*3;SetWindowLongPtrW(steps[i].check,GWLP_ID,base);SetWindowLongPtrW(steps[i].title,GWLP_ID,base+1);SetWindowLongPtrW(steps[i].remove,GWLP_ID,base+2);}
                layoutMoving=true;Transition();
                if(steps.empty()||index==steps.size())FocusEntry();else SetFocus(steps[index].check);
            }
        }
        if(form)RedrawWindow(form,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    LRESULT Key(WPARAM key,HWND source) {
        if(key==VK_ESCAPE){if(picker.IsOpen())picker.Close(true);else if(!busy)Close(true);return 1;}
        if(key==VK_TAB){todo_ui::Fence(tabs,source,GetKeyState(VK_SHIFT)<0);return 1;}
        if(key==VK_RETURN){
            if(source==Get(Notes)&&GetKeyState(VK_CONTROL)>=0)return 0;
            if(source==Get(StepInput)&&GetKeyState(VK_CONTROL)>=0)NewStep();
            else if(GetKeyState(VK_CONTROL)<0||source==Get(Title)||source==Get(Notes))Submit();
            else {wchar_t kind[16]{};GetClassNameW(source,kind,16);if(lstrcmpiW(kind,L"BUTTON")==0)Action(GetDlgCtrlID(source));else return 0;}
            return 1;
        }
        return 0;
    }
    std::wstring Day(calendar::Date day)const {
        if(day==TodayDate())return T(L"今天",L"today");
        wchar_t text[48]{};if(en)swprintf_s(text,L"%04d/%02d/%02d",day.year,day.month,day.day);
        else swprintf_s(text,L"%d月%d日",day.month,day.day);return text;
    }
    std::wstring ScheduleHint()const {
        const auto date=dates.at(Date);const calendar::Date first{date.wYear,date.wMonth,date.wDay};int count=1;todo_ui::Number(Get(Days),1,366,count);
        const auto last=calendar::AddDays(first,count-1).value_or(first);
        if(draft["allDay"].get<bool>())return count==1?T(L"全天 · 结束于 ",L"All day · ends ",L"全天 · 結束於 ")+Day(last):
            T(L"全天 · ",L"All day · ")+Day(first)+T(L" 至 ",L" to ")+Day(last)+T(L"，共 ",L", ")+std::to_wstring(count)+T(L" 天",L" days");
        const auto start=todo_ui::Wide(Clock(dates.at(StartTime))),finish=todo_ui::Wide(Clock(dates.at(EndTime)));
        const auto endDay=count==1&&finish<=start?calendar::AddDays(first,1).value_or(last):last;
        return Day(first)+L" "+start+L" – "+(endDay==first?L"":Day(endDay)+L" ")+finish;
    }
    void DrawButton(const DRAWITEMSTRUCT& item) {
        const int id=static_cast<int>(item.CtlID);const float w=(item.rcItem.right-item.rcItem.left)*96.f/dpi,h=(item.rcItem.bottom-item.rcItem.top)*96.f/dpi;
        const auto dc=item.hDC;const bool disabled=(item.itemState&ODS_DISABLED)!=0,down=(item.itemState&ODS_SELECTED)!=0;
        const bool focus=(item.itemState&ODS_FOCUS)!=0;
        const auto outline=focus?kAccent:kBorder;
        surface->Clear(dc,item.rcItem);
        if(h<2||w<2)return;
        if(countdownAppearance&&(id==CountdownText||id==CountdownBackground)){
            const bool textColor=id==CountdownText;
            const auto rgb=textColor?countdownAppearance->textColor:countdownAppearance->backgroundColor;
            const auto alpha=textColor?countdownAppearance->textAlpha:countdownAppearance->backgroundAlpha;
            Round(dc,{0,0,w,h},dpi,8,down?kPressed:kPaper,outline);
            const float scale=dpi/96.f;
            Gdiplus::Graphics graphics(dc);graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            Gdiplus::SolidBrush fill(Gdiplus::Color(static_cast<BYTE>(alpha),static_cast<BYTE>(rgb>>16),static_cast<BYTE>(rgb>>8),static_cast<BYTE>(rgb)));
            graphics.FillEllipse(&fill,12*scale,(h-20)*.5f*scale,20*scale,20*scale);
            Gdiplus::Pen ring(Gdiplus::Color(56,40,40,48),scale);
            graphics.DrawEllipse(&ring,12*scale,(h-20)*.5f*scale,20*scale,20*scale);
            wchar_t hex[16]{};swprintf_s(hex,L"#%06X",rgb);
            Text(dc,hex,{42,0,w-66,h},dpi,13,kText);
            Text(dc,L"›",{w-24,0,16,h},dpi,18,kDim,DT_CENTER);
            return;
        }
        if(id>=ColorFirst&&id<ColorFirst+6){
            const float selected=swatches[static_cast<std::size_t>(id-ColorFirst)].Value(frameTime);
            const float s=dpi/96.f,size=std::min(20.f+(down?-2.f:4*selected*(1-selected)),w-7)*s,x=(w*s-size)/2,y=(h*s-size)/2;
            Gdiplus::Graphics g(dc);g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const auto color=kColors[id-ColorFirst];
            if(color==CLR_INVALID){
                Gdiplus::Pen edge(Gdiplus::Color(255,210,213,220),s),slash(Gdiplus::Color(255,240,118,118),1.4f*s);
                g.DrawEllipse(&edge,x,y,size,size);g.DrawLine(&slash,x+.20f*size,y+.80f*size,x+.80f*size,y+.20f*size);
            }else{
                Gdiplus::SolidBrush fill(Gdiplus::Color(255,GetRValue(color),GetGValue(color),GetBValue(color)));g.FillEllipse(&fill,x,y,size,size);
            }
            if(selected>0||focus){
                const auto ringColor=Blend(focus?RGB(158,191,251):kPaper,kAccent,selected);
                Gdiplus::Pen ring(Gdiplus::Color(255,GetRValue(ringColor),GetGValue(ringColor),GetBValue(ringColor)),1.6f*s);
                const float pad=(1.f+1.5f*selected)*s;
                g.DrawEllipse(&ring,x-pad,y-pad,size+2*pad,size+2*pad);
            }
            return;
        }
        auto text=todo_ui::Text(item.hwndItem);COLORREF color=disabled?kFaint:kText;
        if(id==CloseButton){
            Round(dc,{7,7,14,14},dpi,7,down?RGB(222,64,58):RGB(255,95,87));
            if(focus||down)Icon(dc,id,{8,8,12,12},dpi,RGB(116,27,24));
            return;
        }
        if(countdown&&id==Reminder){
            Text(dc,text,{0,0,w-56,h},dpi,13,kDim);
            const float left=w-38,top=(h-22)/2,progress=alarm.Value(frameTime);
            Round(dc,{left,top,38,22},dpi,11,Blend(RGB(207,209,216),kAccent,progress),focus?kAccent:CLR_INVALID);
            Round(dc,{left+2+16*progress,top+2,18,18},dpi,9,kPaper);
            return;
        }
        if(id==SaveButton){
            Round(dc,{0,0,w,h},dpi,8,disabled?RGB(179,201,250):down?RGB(35,99,216):kAccent);
            if(focus)Round(dc,{2,2,w-4,h-4},dpi,6,CLR_INVALID,kPaper);
            Text(dc,text,{0,0,w,h},dpi,13,kPaper,DT_CENTER,FW_MEDIUM);return;
        }
        if(id==CancelButton||id==AddStep){Round(dc,{0,0,w,h},dpi,8,down?kSoft:kPaper,outline);}
        else if(id==Pending||id==Complete||id==AllDay||id==Timed||id==CountUp||id==CountDown){
            const auto& state=id==AllDay||id==Timed?timed:id==Pending||id==Complete?completed:countUp;
            float selected=state.Value(frameTime);
            if(id==AllDay||id==Pending||id==CountDown)selected=1-selected;
            const float inset=down?1.f:3.f*selected*(1-selected);
            Round(dc,{inset,inset,w-2*inset,h-2*inset},dpi,7,down?kPressed:Blend(kSoft,kTint,selected),
                focus?kAccent:Blend(kSoft,RGB(141,177,248),selected));
            color=Blend(kDim,kAccent,selected);
            if(id==AllDay||id==Timed){const float content=ui_font::IsChinese(text)?static_cast<float>(text.size())*13.f:static_cast<float>(text.size())*6.6f;
                const float left=(w-content-21)/2;Icon(dc,id,{left,(h-15)/2,15,15},dpi,color);Text(dc,text,{left+21,0,content+3,h},dpi,13,color);return;}
            Text(dc,text,{0,0,w,h},dpi,13,color,DT_CENTER);return;
        }
        else if(dates.count(id)||choices.count(id)){
            const float opacity=id==StartTime||id==EndTime?timed.Value(frameTime):1.f;
            Round(dc,{0,0,w,h},dpi,8,down?kSoft:kPaper,Blend(kPaper,outline,opacity));
            Text(dc,text,{10,0,w-36,h},dpi,13,Blend(kPaper,color,opacity));
            Icon(dc,choices.count(id)?ChevronDown:id==Date?Date:Timed,{w-24,(h-14)/2,14,14},dpi,Blend(kPaper,kFaint,opacity));
            return;
        }
        else if(id>=Today&&id<=Monday){
            const float selected=shortcuts[static_cast<std::size_t>(id-Today)].Value(frameTime);
            Round(dc,{0,0,w,h},dpi,6,down?kPressed:Blend(kSoft,kTint,selected),focus?kAccent:Blend(kSoft,RGB(155,188,252),selected));
            Text(dc,text,{0,0,w,h},dpi,en?11.f:12.f,Blend(kDim,kAccent,selected),DT_CENTER);return;
        }
        else if(id==More){
            const float progress=disclosure.Value(frameTime);
            Text(dc,T(L"更多选项",L"More options",L"更多選項"),{0,0,w*.4f,h},dpi,13,focus?kAccent:Blend(kDim,kText,progress));
            Text(dc,T(L"子任务与备注",L"Sub-steps and notes",L"子任務與備註"),{w*.4f,0,w*.6f-30,h},dpi,12,kFaint,DT_RIGHT);
            Icon(dc,ChevronDown,{w-24,(h-14)/2,14,14},dpi,Blend(kFaint,kAccent,progress),180*progress);return;
        }
        else if(id==DeleteButton)color=kError;
        else if(id>=StepFirst&&(id-StepFirst)%3==0){
            const auto index=static_cast<std::size_t>((id-StepFirst)/3);
            if(index<steps.size()){
                const auto progress=steps[index].checked.Value(frameTime);
                const auto side=16.f-6.f*progress*(1-progress);
                Round(dc,{(w-side)/2,(h-side)/2,side,side},dpi,8,Blend(kPaper,kAccent,progress),Blend(kBorder,kAccent,progress));
                Text(dc,L"✓",{0,0,w,h},dpi,11,kPaper,DT_CENTER);text.clear();
            }
        }
        if(!text.empty())Text(dc,text,{0,0,w,h},dpi,13,color,DT_CENTER);
        if(focus&&id!=CancelButton&&id!=AddStep)Round(dc,{1,1,w-2,h-2},dpi,6,CLR_INVALID,kAccent);
    }
    void Draw(HWND target,HDC dc) {
        if(!surface)return;RECT client{};GetClientRect(target,&client);surface->Clear(dc,client);
        if(target==form){
            const auto focus=GetFocus();
            for(const auto& label:labels)Text(dc,label.text,label.bounds,dpi,13,Blend(kPaper,kDim,label.bounds.height/34));
            for(const auto& [control,rect]:frames)Round(dc,rect,dpi,8,kPaper,control==focus?kAccent:kBorder);
            Icon(dc,Title,{11,12,14,14},dpi,kFaint);
            if(countdown)return;
            Round(dc,durationFrame,dpi,8,kPaper,focus==Get(Days)?kAccent:kBorder);
            Text(dc,T(L"天",en&&todo_ui::Text(Get(Days))==L"1"?L"day":L"days"),
                {durationFrame.Right()-58,durationFrame.y,30,durationFrame.height},dpi,12,kDim,DT_CENTER);
            Text(dc,ScheduleHint(),hintFrame,dpi,11,kDim);
        }
        else if(target==window){
            Round(dc,{0,0,width,height},dpi,kRadius,CLR_INVALID,kBorder);
            const auto heading=countdown?T(L"倒数日",L"Countdown",L"倒數日"):
                existing?T(L"编辑任务",L"Edit task",L"編輯任務"):T(L"添加任务",L"Add task",L"新增任務");
            Text(dc,heading,{48,13,width-96,30},dpi,17,kText,DT_CENTER,FW_SEMIBOLD);
            if(contentHeight>viewportHeight+1){
                const float size=std::max(20.f,viewportHeight*viewportHeight/contentHeight);
                const float top=kHeader+scroll*(viewportHeight-size)/(contentHeight-viewportHeight);
                Round(dc,{width-10,top,4,size},dpi,2,RGB(207,209,217));
            }
            if(!feedback.empty())Text(dc,feedback,{kMargin,height-kFooter,width-2*kMargin,20},dpi,11,kError);
        }
    }
    void Close(bool restore) {
        auto keep=shared_from_this();if(closing)return;closing=true;
        if(timer||window){formTicker.Stop();timer=false;}
        const auto old=window,oldOwner=owner,focus=returnFocus;const bool enable=ownerWasEnabled;auto notify=std::move(closed);picker.Close(false);
        window=nullptr;ownerWasEnabled=false;
        if(enable&&IsWindow(oldOwner))EnableWindow(oldOwner,TRUE);
        const bool canRestore=restore&&IsWindow(oldOwner)&&IsWindowEnabled(oldOwner);
        if(canRestore&&old&&IsWindow(old)&&GetForegroundWindow()==old)foreground.Release();else foreground.Reset();
        if(old){SetWindowLongPtrW(old,GWLP_USERDATA,0);if(form)SetWindowLongPtrW(form,GWLP_USERDATA,0);if(viewport)SetWindowLongPtrW(viewport,GWLP_USERDATA,0);DestroyWindow(old);}
        form=nullptr;viewport=nullptr;tabs.clear();steps.clear();surface.reset();save={};nowProvider={};
        if(canRestore)SetFocus(IsWindow(focus)?focus:oldOwner);
        if(notify)notify();
    }
    void Handle(const std::string& text) {
        const auto message=Json::parse(text,nullptr,false);
        if(closing||!message.is_object()||message.value("version",0)!=1||message.value("scope",std::string{})!="todo-editor")return;
        const auto action=message.value("action",std::string{});
        if(action=="save")SaveCommands(message.value("commands",Json{}));else if(action=="delete")Delete();else if(action=="close")Close(true);
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
        auto* raw=reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE){raw=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(raw));}
        if(!raw)return DefWindowProcW(hwnd,message,wp,lp);const auto self=raw->shared_from_this();
        switch(message){
        case WM_SETTINGCHANGE:
            if(self->timer)self->Transition(false);
            break;
        case WM_PAINT:{PAINTSTRUCT paint{};const auto dc=BeginPaint(hwnd,&paint);self->Draw(hwnd,dc);EndPaint(hwnd,&paint);return 0;}
        case WM_PRINTCLIENT:self->Draw(hwnd,reinterpret_cast<HDC>(wp));return 0;
        case WM_ERASEBKGND:return 1;
        case WM_COMMAND:
            if(hwnd!=self->window)return SendMessageW(self->window,message,wp,lp);
            if(HIWORD(wp)==BN_CLICKED&&lp)PostMessageW(self->window,todo_ui::ActionMessage,wp,lp);
            else if(HIWORD(wp)==EN_CHANGE&&!self->initializing){
                if(!self->feedback.empty()){
                    self->feedback.clear();
                    InvalidateRect(self->window,nullptr,FALSE);
                }
                self->UpdateSave();
                if(LOWORD(wp)==Days)InvalidateRect(self->form,nullptr,FALSE);
            }
            else if(HIWORD(wp)==EN_KILLFOCUS&&self->form)InvalidateRect(self->form,nullptr,FALSE);
            return 0;
        case todo_ui::ActionMessage:
            if(IsWindow(reinterpret_cast<HWND>(lp))&&IsChild(hwnd,reinterpret_cast<HWND>(lp))&&GetDlgCtrlID(reinterpret_cast<HWND>(lp))==LOWORD(wp))self->Action(LOWORD(wp));return 0;
        case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:case WM_CTLCOLORLISTBOX:
            return self->surface?self->surface->Color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp)):DefWindowProcW(hwnd,message,wp,lp);
        case WM_DRAWITEM:{
            if(!self->surface)return FALSE;self->DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;
        }
        case todo_ui::KeyMessage:return self->Key(wp,reinterpret_cast<HWND>(lp));
        case todo_ui::FocusMessage:self->Focus(reinterpret_cast<HWND>(lp));return 0;
        case WM_MOUSEWHEEL:self->Scroll(self->scroll-GET_WHEEL_DELTA_WPARAM(wp)/120.f*48);return 0;
        case WM_LBUTTONDOWN:
            if(hwnd==self->form){
                const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                for(const auto& [control,bounds]:self->frames){
                    const auto box=Pixels(bounds,self->dpi);
                    if(PtInRect(&box,point)){SetFocus(control);break;}
                }
            }
            if(hwnd==self->window&&GET_Y_LPARAM(lp)<todo_ui::Px(kHeader,self->dpi)){ReleaseCapture();return SendMessageW(hwnd,WM_NCLBUTTONDOWN,HTCAPTION,lp);}return 0;
        case WM_DPICHANGED:{
            if(self->timer)self->Transition(false);
            self->picker.Close(false);
            self->dpi=HIWORD(wp);if(self->surface){auto old=self->surface->font;self->surface->dpi=self->dpi;
                self->surface->font=CreateFontW(-todo_ui::Px(13,self->dpi),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,ui_font::Family(L"待办"));
                for(auto control:self->tabs)SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(self->surface->font),TRUE);if(old)DeleteObject(old);}
            const auto rect=*reinterpret_cast<RECT*>(lp);SetWindowPos(hwnd,nullptr,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,SWP_NOZORDER|SWP_NOACTIVATE);
            ConfigureRoundedWindow(hwnd,kRadius*self->dpi/96.f,true);self->Layout();if(self->surface)self->surface->Refresh();return 0;
        }
        case WM_CLOSE:if(!self->busy)self->Close(true);return 0;
        case WM_DESTROY:
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);if(hwnd==self->window){self->window=nullptr;self->Close(false);}return 0;
        default:break;
        }
        return DefWindowProcW(hwnd,message,wp,lp);
    }
};

TodoSheetWindow::TodoSheetWindow()=default;
TodoSheetWindow::~TodoSheetWindow(){if(impl_)impl_->closed={};Close(false);}
void TodoSheetWindow::SetLanguage(std::string_view code){
    language=code=="en"?Language::English:code=="zh-TW"?Language::Traditional:Language::Simplified;
}
void TodoSheetWindow::SetEnglish(bool value){SetLanguage(value?"en":"zh-CN");}
bool TodoSheetWindow::Open(HINSTANCE instance,HWND owner,RECT host,unsigned dpi,const calendar::Preferences&,
    const todo::ILocalTimePort& time,todo::Command seed,todo::Millis now,std::optional<todo::TaskView> existing,Save save,Closed closed,Now nowProvider,Mode mode,
    std::optional<CountdownAppearance> countdownAppearance,bool timedSeed,std::optional<RECT> trigger) {
    if(IsOpen()){ForegroundLease::TakeForeground(Handle());return true;}
    if(!IsWindow(owner)||!dpi||!save||host.right<=host.left||host.bottom<=host.top||
        (seed.type==todo::CommandType::Update&&!existing)||(seed.type==todo::CommandType::Add&&!seed.patch.schedule))return false;
    if(mode==Mode::Countdown&&!existing)return false;
    if(mode==Mode::Task&&!todo::ValidQuadrant(existing?existing->quadrant:seed.patch.quadrant.value_or(todo::DefaultQuadrant)))return false;
    auto state=std::make_shared<Impl>();state->countdown=mode==Mode::Countdown;state->instance=instance;state->owner=owner;state->returnFocus=GetFocus();
    if(state->countdown){state->countdownAppearance=countdownAppearance.value_or(CountdownAppearance{});state->originalAppearance=state->countdownAppearance;}
    state->time=&time;state->seed=std::move(seed);state->existing=std::move(existing);state->openedAt=now;
    state->save=std::move(save);state->closed=std::move(closed);state->nowProvider=std::move(nowProvider);
    if(!state->MakeDraft(timedSeed))return false;
    WNDCLASSEXW wc{sizeof(wc)};wc.hInstance=instance;wc.lpfnWndProc=Impl::Proc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=kClass;
    if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;wc.lpszClassName=kBodyClass;
    if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
    RECT source=host;
    if(!state->countdown){
        if(trigger){
            source=*trigger;
            if(source.right<source.left)std::swap(source.right,source.left);
            if(source.bottom<source.top)std::swap(source.bottom,source.top);
        }else{
            POINT cursor{};RECT bounds{};
            if(GetWindowRect(owner,&bounds)&&GetCursorPos(&cursor)&&PtInRect(&bounds,cursor))
                source={cursor.x,cursor.y,cursor.x+1,cursor.y+1};
        }
    }
    const auto display=MonitorFromRect(&source,MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitor{sizeof(monitor)};if(!GetMonitorInfoW(display,&monitor))return false;
    if(!state->countdown&&display!=MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST)){
        UINT x=0,y=0;
        if(SUCCEEDED(GetDpiForMonitor(display,MDT_EFFECTIVE_DPI,&x,&y))&&x)dpi=x;
    }
    state->dpi=dpi;
    const auto area=monitor.rcWork;const int width=std::min(MulDiv(state->countdown?380:kWidth,static_cast<int>(dpi),96),static_cast<int>(area.right-area.left));
    const int height=std::min(MulDiv(state->PreferredHeight(),static_cast<int>(dpi),96),static_cast<int>(area.bottom-area.top)-MulDiv(32,static_cast<int>(dpi),96));
    if(width<=0||height<=0)return false;
    std::optional<POINT> origin;
    int left=0,top=0;
    if(state->countdown){
        left=std::clamp(static_cast<int>((host.left+host.right)/2)-width/2,static_cast<int>(area.left),static_cast<int>(area.right)-width);
        top=area.top+(area.bottom-area.top-height)/2;
    }else{
        const auto placement=NextTo(source,area,width,height,dpi);
        left=placement.bounds.left;top=placement.bounds.top;
        state->aboveSource=placement.above;origin=placement.origin;
    }
    auto caption=state->countdown?state->T(L"倒数日",L"Countdown",L"倒數日"):state->T(L"Lume 待办",L"Lume task",L"Lume 待辦");if(state->existing)caption+=L" · "+todo_ui::Wide(state->existing->title);
    state->window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_CONTROLPARENT,kClass,caption.c_str(),WS_POPUP|WS_CLIPCHILDREN,
        left,top,width,height,owner,nullptr,instance,state.get());if(!state->window)return false;impl_=state;
    window_layer::Register(state->window,window_layer::Kind::ExplicitTool,owner);
    ConfigureRoundedWindow(state->window,kRadius*dpi/96.f,true);
    if(!state->CreateControls()){state->closed={};state->Close(false);impl_.reset();return false;}
    state->SyncShortcut();state->layoutMoving=true;state->Transition(false);
    state->initializing=false;state->foreground.RecordForeground(state->window);
    state->ownerWasEnabled=IsWindowEnabled(owner)!=FALSE;
    if(state->ownerWasEnabled)EnableWindow(owner,FALSE);
    const auto window=state->window;state->surface->AttachOpaque(window,kRadius,origin);state->surface->Show(state->Get(Title));
    if(state->closing||!IsWindow(window))return false;
    state->foreground.Activate();SetFocus(state->Get(Title));
    return true;
}
void TodoSheetWindow::Close(bool restore){auto state=std::move(impl_);if(state)state->Close(restore);}
HWND TodoSheetWindow::Handle()const noexcept{return impl_?impl_->window:nullptr;}
bool TodoSheetWindow::IsOpen()const noexcept{return Handle()!=nullptr;}
std::optional<TodoSheetWindow::CountdownAppearance> TodoSheetWindow::CountdownColors()const{
    return impl_?impl_->countdownAppearance:std::nullopt;
}
bool TodoSheetWindow::Receive(std::string_view message){if(!IsOpen())return false;const auto state=impl_;state->Handle(std::string(message));return true;}
bool TodoSheetWindow::Receive(HWND window,std::string_view message){
    wchar_t name[64]{};if(!IsWindow(window)||!GetClassNameW(window,name,64)||std::wstring_view(name)!=kClass)return false;
    auto* raw=reinterpret_cast<Impl*>(GetWindowLongPtrW(window,GWLP_USERDATA));if(!raw)return false;
    const auto state=raw->shared_from_this();state->Handle(std::string(message));return true;
}
} // namespace lume::platform::windows
