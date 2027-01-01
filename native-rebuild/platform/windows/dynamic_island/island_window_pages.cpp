// Page, card and overlay renderers split out of island_window.cpp.
#include "platform/windows/dynamic_island/island_window_impl.h"

namespace lume::platform::windows {

void IslandWindow::Impl::ToolsView(float w, float h, float alpha) {
        toolHits.clear();
        if(alpha<=.01f)return;
        auto& c=*canvas;
        const bool clipboard=page==IslandPage::Clipboard;
        clipboardOffset=std::min(clipboardOffset,tools->history.size()>5?tools->history.size()-5:0);
        const auto columns=FileColumns(w);
        fileOffset=std::min(fileOffset,tools->files.size()>columns?tools->files.size()-columns:0);
        if(toolInteraction.Dragging()&&(page!=toolDragPage||ToolIds(clipboard)!=toolDragOrigin))CancelToolDrag();
        const auto collection=ToolCollection(clipboard);
        const auto layout=ToolLayout(collection,w,h,toolInteraction.Dragging());
        const double now=Seconds();
        const auto& motion=toolMotion.Update(collection,layout,toolPointer,toolInteraction.Dragged(),toolPrimary,
            toolDragOffset,toolMotionAt?static_cast<float>(now-toolMotionAt):.016f,!Animations());
        toolMotionAt=now;
        if(hwnd){
            if(toolMotion.Active()||toolInteraction.Dragging())EnsureContentClock();
            else PauseClockIfIdle();
        }
        const auto addHit=[&](WidgetRect r,int action){
            const float right=std::min(w-14,r.x+r.width),bottom=std::min(h-30,r.y+r.height);
            r.x=std::max(14.f,r.x);r.y=std::max(32.f,r.y);r.width=right-r.x;r.height=bottom-r.y;
            // Floating cells draw last and must also win overlapping hits.
            if(r.width>0&&r.height>0)toolHits.insert(toolHits.begin(),{r,action,{}});
        };
        c.PushClip({14,32,w-28,h-62});
        for(const auto& slot:motion.slots){
            c.Rounded(slot,clipboard?5.f:7.f,0xffffff,.035f*alpha);
            c.DashedRounded({slot.x+.5f,slot.y+.5f,slot.width-1,slot.height-1},clipboard?5.f:7.f,0xffffff,.22f*alpha);
        }
        c.PopClip();
        const auto empty=[&](const std::wstring& title,const std::wstring& hint){
            c.Text(title,{20,82,w-40,22},12,0xffffff,.76f*alpha,WidgetTextWeight::Medium,WidgetTextAlign::Center);
            c.Text(hint,{20,108,w-40,18},10.5f,0xffffff,.38f*alpha,WidgetTextWeight::Normal,WidgetTextAlign::Center);
        };
        const auto scrollBar=[&](std::size_t total,std::size_t shown,std::size_t offset,float top,float track){
            if(total<=shown)return;
            const float thumb=std::max(12.f,track*static_cast<float>(shown)/static_cast<float>(total));
            c.Rounded({w-11,top+static_cast<float>(offset)/(total-shown)*(track-thumb),2,thumb},1,0xffffff,.26f*alpha);
        };
        if(clipboard){
            constexpr std::size_t rows=5;
            constexpr float top=35,rowHeight=24;
            if(tools->history.empty())empty(view.english?L"No clipboard history":L"还没有剪贴板记录",
                view.english?L"Text, images and files appear here":L"复制的文字、图片和文件会显示在这里");
            c.PushClip({14,32,w-28,h-62});
            for(const auto& cell:motion.cells){
                const auto index=cell.index;
                const auto r=cell.bounds;const float x=r.x,y=r.y;
                const int action=ClipboardItemFirst+static_cast<int>(index);
                const bool held=toolInteraction.Dragging()&&collection.items[index].id==toolPrimary;
                if(held)c.Rounded(r,5,0x1c1c1e,.96f*alpha);
                else if(hoverHit==action)c.Rounded(r,5,0xffffff,.055f*alpha);
                const auto& entry=*tools->history[index];
                const bool copied=copiedHit==action;
                if(copied){c.Line(x+7,y+11,x+10,y+14,Green,alpha,1.4f);c.Line(x+10,y+14,x+16,y+6,Green,alpha,1.4f);}
                else if(entry.kind==IslandClip::Kind::Image&&entry.thumbnail){
                    const auto& icon=entry.thumbnail;const float fit=std::min(19.f/icon->width,19.f/icon->height);
                    c.ImageBitmap(icon,{x+4+(19-icon->width*fit)/2,y+1+(19-icon->height*fit)/2,icon->width*fit,icon->height*fit},alpha);
                }else if(entry.kind==IslandClip::Kind::Files){
                    c.Rounded({x+5,y+5,16,13},2,0xffffff,.75f*alpha);
                    c.Line(x+7,y+3,x+12,y+3,0xffffff,.75f*alpha,2);
                }else{
                    c.ImageResource(6211,{x+7,y+3,13,16});
                }
                auto label=copied?(view.english?L"Copied":L"已拷贝"):IslandClipLabel(entry,view.english);
                for(auto& character:label)if(character==L'\r'||character==L'\n'||character==L'\t')character=L' ';
                c.Text(FitWeightedText(c,label,r.width-65,11.5f,WidgetTextWeight::Normal),{x+27,y,r.width-65,22},11.5f,
                    copied?Green:0xffffff,(copied?1.f:.88f)*alpha,WidgetTextWeight::Normal);
                addHit(r,action);
                if(!held){
                    const WidgetRect remove{x+r.width-24,y+1,22,20};
                    DrawToolDelete(remove,ClipboardDeleteFirst+static_cast<int>(index),alpha);
                    addHit(remove,ClipboardDeleteFirst+static_cast<int>(index));
                }
            }
            c.PopClip();
            scrollBar(tools->history.size(),rows,clipboardOffset,top,rows*rowHeight-3);
            c.Text(view.english?L"Clipboard history":L"剪贴板历史",{18,h-22,w-90,16},9,0xffffff,.36f*alpha);
        }else{
            c.PushClip({14,32,w-28,h-62});
            for(const auto& motionCell:motion.cells){
                const auto index=motionCell.index;const int action=3100+static_cast<int>(index);
                const auto r=motionCell.bounds;const float x=r.x,y=r.y,cell=r.width+4;
                const bool tileHovered=hoverHit==action||hoverHit==3200+static_cast<int>(index);
                float reveal=1;
                const auto arrival=std::find(arrivingFiles.begin(),arrivingFiles.end(),tools->files[index]);
                if(fileArrivalAt>=0&&arrival!=arrivingFiles.end()){
                    const float t=std::clamp(static_cast<float>((Seconds()-fileArrivalAt-static_cast<float>(arrival-arrivingFiles.begin())*.025)/.28),0.f,1.f);
                    reveal=1-std::pow(1-t,3.f);
                }
                const float dy=(1-reveal)*14,ink=alpha*reveal*(fileDragOver?.23f:1.f);
                if(tileHovered&&!motionCell.floating)c.Rounded(r,7,0xffffff,.055f*alpha);
                const auto icon=fileIcons.Find(tools->files[index]);
                const float side=40*(.8f+.2f*reveal)*motionCell.scale;
                if(icon)c.ImageBitmap(icon,{x+(cell-side-4)/2,y+11+dy+(40-side)/2-motionCell.lift,side,side},ink);
                else{c.Rounded({x+(cell-30)/2,y+13+dy-motionCell.lift,26,33},3,0xcbd3e2,.85f*ink);}
                const auto label=std::filesystem::path(tools->files[index]).filename().wstring();
                c.Text(FitWeightedText(c,label,cell-8,10.5f,WidgetTextWeight::Normal),{x+2,y+62+dy,cell-8,20},10.5f,0xffffff,.9f*ink,
                    WidgetTextWeight::Normal,WidgetTextAlign::Center);
                if(tileHovered&&!motionCell.floating){
                    const float cx=x+cell-14;
                    c.Line(cx-2,y+4,cx+2,y+8,0xffffff,.64f*alpha,1);c.Line(cx+2,y+4,cx-2,y+8,0xffffff,.64f*alpha,1);
                }
                addHit(r,action);
                if(!toolInteraction.Dragging())addHit({x+r.width-20,y-2,20,18},3200+static_cast<int>(index));
            }
            c.PopClip();
            scrollBar(tools->files.size(),columns,fileOffset,43,80);
            if(fileDragOver||tools->files.empty()){
                c.DashedRounded({14.5f,35.5f,w-29,h-68},12,0xffffff,(fileDragOver?.66f:.28f)*alpha,1.2f);
                c.ImageResource(6212,{w/2-13,59,26,26});
                c.Text(view.english?L"Release to stage files":L"松开即可暂存",{24,96,w-48,21},12,0xffffff,.94f*alpha,WidgetTextWeight::Medium,WidgetTextAlign::Center);
            }else if(stagedCount){
                c.Text(view.english?L"Files ready":L"已暂存 "+std::to_wstring(stagedCount)+L" 个文件",{18,137,w-36,17},10,Green,.85f*alpha,WidgetTextWeight::Normal,WidgetTextAlign::Center);
            }
            if(!tools->files.empty()){
                c.Text(copiedHit==204?(view.english?L"Copied":L"已拷贝"):(view.english?L"Copy all":L"复制全部"),
                    {18,h-22,w-90,16},9,copiedHit==204?Green:0xffffff,(copiedHit==204?1.f:.48f)*alpha);
                toolHits.push_back({{14,h-26,84,24},204,{}});
            }
        }
        const int clear=clipboard?202:203;
        c.Text(view.english?L"Clear":L"清除",{w-61,h-23,39,18},10,0xffffff,(hoverHit==clear?.9f:.48f)*alpha,WidgetTextWeight::Normal,WidgetTextAlign::Right);
        toolHits.push_back({{w-66,h-27,50,24},clear,{}});
        for(auto& hit:toolHits)hit.rect.x+=viewSlide;
    }

void IslandWindow::Impl::EnsureCalendar() {
        if(calendarYear)return;
        calendarYear=today.year;calendarMonth=today.month;calendarSelected=today;
    }

void IslandWindow::Impl::ResetCalendar() {
        calendarYear=0;EnsureCalendar();
        monthMotion.start=dayMotion.start=calendarHoverAt=calendarPillAt=-1;
        calendarHover=calendarHoverBefore=-1;calendarPill=false;
    }

float IslandWindow::Impl::Progress(double start, double seconds) {
        return start<0?1.f:static_cast<float>(std::clamp((Seconds()-start)/seconds,0.,1.));
    }

bool IslandWindow::Impl::CalendarAnimating() const {
        const double now=Seconds();
        const auto live=[&](double start,double seconds){return start>=0&&now-start<seconds;};
        return live(monthMotion.start,MonthSeconds)||live(dayMotion.start,DaySeconds)||
            live(calendarHoverAt,HoverSeconds)||live(calendarPillAt,PillSeconds);
    }

double IslandWindow::Impl::StartCalendarMotion() {
        if(!hwnd||!Animations())return -1;
        EnsureContentClock();
        return Seconds();
    }

void IslandWindow::Impl::ShiftCalendarMonth(int step) {
        EnsureCalendar();
        const calendar::Date from{calendarYear,calendarMonth,1};
        int month=calendarMonth+step,year=calendarYear;
        while(month<1){month+=12;--year;}
        while(month>12){month-=12;++year;}
        if(year<1901||year>2099)return;
        calendarYear=year;calendarMonth=month;
        monthMotion={StartCalendarMotion(),step>0?1:-1,from};
        Place();
    }

void IslandWindow::Impl::SelectCalendarDay(calendar::Date day) {
        EnsureCalendar();
        if(day==calendarSelected)return;
        dayMotion={StartCalendarMotion(),day>calendarSelected?1:-1,calendarSelected};
        calendarSelected=day;
        Place();
    }

void IslandWindow::Impl::CalendarToday() {
        EnsureCalendar();
        if(calendarYear!=today.year||calendarMonth!=today.month){
            const calendar::Date from{calendarYear,calendarMonth,1};
            const int direction=calendar::Date{today.year,today.month,1}>from?1:-1;
            calendarYear=today.year;calendarMonth=today.month;
            monthMotion={StartCalendarMotion(),direction,from};
        }
        SelectCalendarDay(today);
        Place();
    }

float IslandWindow::Impl::CalendarTag(float x, float y, const std::wstring& label, const std::wstring& suffix, bool hot, float alpha) {
        auto& c=*canvas;
        const float labelWidth=c.MeasureText(label,10.5f,WidgetTextWeight::Medium);
        const float suffixWidth=suffix.empty()?0:c.MeasureText(suffix,10.5f,WidgetTextWeight::Medium)+5;
        const float tagWidth=labelWidth+suffixWidth+16;
        c.Rounded({x,y,tagWidth,20},10,hot?CalendarRed:0xffffff,(hot?.16f:.08f)*alpha);
        c.Text(label,{x+8,y,labelWidth+2,20},10.5f,hot?0xff6961:0xffffff,alpha,WidgetTextWeight::Medium);
        if(!suffix.empty())c.Text(suffix,{x+8+labelWidth+5,y,suffixWidth,20},10.5f,0xffffff,.58f*alpha,WidgetTextWeight::Medium);
        return tagWidth;
    }

void IslandWindow::Impl::WeatherGlyph(float x, float y, float alpha) {
        auto& c=*canvas;
        const int code=weather.code;
        const bool clear=code<=1,rain=(code>=51&&code<=67)||(code>=80&&code<=82)||(code>=95&&code<=99),snow=(code>=71&&code<=77)||code==85||code==86;
        if(code<=2){
            if(weather.isDay)c.Ellipse({x+(clear?3.f:10.f),y+(clear?0.f:-1.f),clear?14.f:10.f,clear?14.f:10.f},0xffd60a,alpha);
            else c.AnnularSector(x+(clear?10.f:16.f),y+6,0,clear?6.f:5.f,200,220,0xf2f2f7,alpha);
            if(clear)return;
        }
        const std::uint32_t cloud=rain||snow||code>=45?0xc7c7cc:0xe5e5ea;
        c.Ellipse({x+2,y+4,10,10},cloud,alpha);
        c.Ellipse({x+7,y+1,12,12},cloud,alpha);
        c.Rounded({x,y+8,21,7},3.5f,cloud,alpha);
        if(rain)for(int i=0;i<3;++i)c.Line(x+5+static_cast<float>(i)*5,y+17,x+3+static_cast<float>(i)*5,y+21,0x64d2ff,alpha,1.5f);
        if(snow)for(int i=0;i<3;++i)c.Ellipse({x+4+static_cast<float>(i)*5,y+17,3,3},0xffffff,alpha);
    }

std::wstring IslandWindow::Impl::CalendarWeekday(calendar::Date d) const {
        static constexpr const wchar_t* zh[7]{L"星期日",L"星期一",L"星期二",L"星期三",L"星期四",L"星期五",L"星期六"};
        static constexpr const wchar_t* en[7]{L"Sunday",L"Monday",L"Tuesday",L"Wednesday",L"Thursday",L"Friday",L"Saturday"};
        const int index=std::clamp(calendar::Weekday(d),0,6);
        return view.english?en[index]:zh[index];
    }

int IslandWindow::Impl::CalendarKey(calendar::Date d) { return d.year * 10000 + d.month * 100 + d.day; }

const IslandWindow::Impl::CalendarInfo& IslandWindow::Impl::CachedCalendarInfo(calendar::Date d) {
        const int key = CalendarKey(d);
        const auto found = calendarInfo.find(key);
        if (found != calendarInfo.end()) return found->second;
        const auto lunar = calendar::LookupLunar(d);
        CalendarInfo info;
        info.lunarDate = text::Wide(lunar.lunarDate);
        if (!lunar.festivals.empty()) {
            info.mark = text::Wide(lunar.festivals.front());
            info.festival = true;
        } else if (!lunar.solarTerm.empty()) {
            info.mark = text::Wide(lunar.solarTerm);
        }
        if (calendarInfo.size() >= 256) calendarInfo.clear();
        return calendarInfo.emplace(key, std::move(info)).first->second;
    }

std::pair<std::wstring, bool> IslandWindow::Impl::CalendarMark(calendar::Date d) {
        const auto& info = CachedCalendarInfo(d);
        return {info.mark, info.festival};
    }

void IslandWindow::Impl::CalendarDayPane(calendar::Date d, float x, float y, float paneWidth, float alpha) {
        if(alpha<=.01f)return;
        auto& c=*canvas;
        const bool isToday=d==today;
        const auto weekday=CalendarWeekday(d);
        c.Text(isToday?(view.english?L"Today · "+weekday:L"今天 · "+weekday):weekday,{x,y,paneWidth,15},11,
            isToday?CalendarRed:0xffffff,(isToday?1.f:.58f)*alpha,WidgetTextWeight::Semibold);
        c.Text(std::to_wstring(d.day),{x-1,y+14,paneWidth,48},40,0xffffff,alpha,WidgetTextWeight::Bold);
        const auto& lunar=CachedCalendarInfo(d);
        const std::wstring week=view.english?L"Week "+std::to_wstring(IsoWeek(d)):L"第"+std::to_wstring(IsoWeek(d))+L"周";
        const std::wstring line=view.english||lunar.lunarDate.empty()?week:lunar.lunarDate+L" · "+week;
        c.Text(FitWeightedText(c,line,paneWidth,10.5f,WidgetTextWeight::Normal),{x,y+62,paneWidth,15},10.5f,0xffffff,.58f*alpha);
        if(isToday&&weather.available){
            WeatherGlyph(x,y+86,alpha);
            const auto temperature=std::to_wstring(weather.temperature)+L"°";
            const float tw=c.MeasureText(temperature,15,WidgetTextWeight::Semibold);
            c.Text(temperature,{x+28,y+82,tw+2,22},15,0xffffff,alpha,WidgetTextWeight::Semibold);
            const float rx=x+28+tw+7,rw=std::max(1.f,x+paneWidth-rx);
            c.Text(FitWeightedText(c,weather.condition,rw,10,WidgetTextWeight::Normal),{rx,weather.hasRange?y+80:y+86,rw,13},10,0xffffff,.58f*alpha);
            if(weather.hasRange)
                c.Text(std::to_wstring(weather.low)+L"° / "+std::to_wstring(weather.high)+L"°",{rx,y+92,rw,13},10,0xffffff,.58f*alpha);
        }
        const float tagY=y+ModuleHeight-20;
        c.PushClip({x,tagY,paneWidth+14,20});
        const auto mark=CalendarMark(d);
        if(isToday){
            if(!mark.first.empty())CalendarTag(x,tagY,(view.english?L"Today · ":L"今日 · ")+mark.first,{},mark.second,alpha);
            else for(int offset=1;offset<=60;++offset){
                const auto next=calendar::AddDays(d,offset);if(!next)break;
                const auto upcoming=CalendarMark(*next);if(upcoming.first.empty())continue;
                const std::wstring when=offset==1?(view.english?L"tomorrow":L"明天"):
                    view.english?L"in "+std::to_wstring(offset)+L" days":std::to_wstring(offset)+L" 天后";
                CalendarTag(x,tagY,upcoming.first,when,false,alpha);
                break;
            }
        }else{
            const auto days=CivilDays(d)-CivilDays(today);
            const auto count=std::to_wstring(days<0?-days:days);
            const std::wstring relative=days==1?(view.english?L"Tomorrow":L"明天"):days==-1?(view.english?L"Yesterday":L"昨天"):
                view.english?(days>0?L"In "+count+L" days":count+L" days ago"):count+(days>0?L" 天后":L" 天前");
            float at=x;
            if(!mark.first.empty())at+=CalendarTag(at,tagY,mark.first,{},mark.second,alpha)+5;
            CalendarTag(at,tagY,relative,{},false,alpha);
        }
        c.PopClip();
    }

void IslandWindow::Impl::CalendarHeader(int year, int month, float x, float y, float alpha) {
        if(alpha<=.01f)return;
        static constexpr const wchar_t* zh[12]{L"一月",L"二月",L"三月",L"四月",L"五月",L"六月",L"七月",L"八月",L"九月",L"十月",L"十一月",L"十二月"};
        static constexpr const wchar_t* en[12]{L"January",L"February",L"March",L"April",L"May",L"June",L"July",L"August",L"September",L"October",L"November",L"December"};
        auto& c=*canvas;
        const std::wstring name=view.english?en[month-1]:zh[month-1];
        const float nameWidth=c.MeasureText(name,13,WidgetTextWeight::Semibold);
        c.Text(name,{x,y,nameWidth+2,20},13,0xffffff,alpha,WidgetTextWeight::Semibold);
        c.Text(std::to_wstring(year),{x+nameWidth+4,y,44,20},13,0xffffff,.34f*alpha,WidgetTextWeight::Medium);
    }

float IslandWindow::Impl::CalendarHoverAlpha(int id) const {
        const float t=EaseOut(Progress(calendarHoverAt,HoverSeconds));
        if(id==calendarHover)return t;
        if(id==calendarHoverBefore)return 1-t;
        return 0;
    }

void IslandWindow::Impl::CalendarGrid(int year, int month, WidgetRect area, float alpha, bool interactive) {
        if(alpha<=.01f)return;
        auto& c=*canvas;
        const int first=(calendar::Weekday({year,month,1})+6)%7,days=calendar::DaysInMonth(year,month);
        const int rows=(first+days+6)/7;
        const float cellWidth=area.width/7,cellHeight=area.height/static_cast<float>(rows);
        for(int day=1;day<=days;++day){
            const int index=first+day-1,column=index%7,row=index/7;
            const calendar::Date date{year,month,day};
            const float cx=area.x+cellWidth*(static_cast<float>(column)+.5f),cy=area.y+cellHeight*(static_cast<float>(row)+.5f)-1;
            const bool isToday=date==today,selected=date==calendarSelected&&!isToday;
            const int id=CalendarDayHit+day;
            if(isToday)c.Ellipse({cx-9.5f,cy-9.5f,19,19},CalendarRed,alpha);
            else{
                const float hover=interactive?CalendarHoverAlpha(id):0;
                const float pop=selected?SpringSettle(Progress(dayMotion.start,DaySeconds)):1;
                const float radius=9.5f*(.6f+.4f*std::max(selected?pop:0.f,hover));
                const float fill=std::max(selected?.2f*std::min(1.f,EaseOut(Progress(dayMotion.start,DaySeconds))*1.2f):0.f,.1f*hover);
                if(fill>0)c.Ellipse({cx-radius,cy-radius,radius*2,radius*2},0xffffff,fill*alpha);
            }
            const bool weekend=column>=5;
            const bool past=date<today;
            const float shade=isToday?1.f:past?.34f:weekend?.58f:.96f;
            c.Text(std::to_wstring(day),{cx-cellWidth/2,cy-8,cellWidth,16},10.5f,0xffffff,shade*alpha,
                isToday?WidgetTextWeight::Bold:WidgetTextWeight::Medium,WidgetTextAlign::Center);
            if(const auto mark=CalendarMark(date);!mark.first.empty())
                c.Ellipse({cx-1.5f,cy+7,3,3},isToday?0xffffff:mark.second?CalendarRed:0xffffff,(isToday||mark.second?1.f:.58f)*alpha);
            if(interactive)workspaceHits.push_back({{cx-cellWidth/2,area.y+cellHeight*static_cast<float>(row),cellWidth,cellHeight},id,{}});
        }
    }

void IslandWindow::Impl::CalendarCard(WidgetRect card, float alpha) {
        if(alpha<=.01f)return;
        if(const auto style=DesktopCalendarStyle(display.calendarStyle)){
            desktopCards.Calendar(*canvas,card,*style,compactData.time,CanvasDpi(),alpha);
            return;
        }
        EnsureCalendar();
        if(display.calendarStyle==IslandCalendarStyle::ChineseAlmanac){
            if(!almanacReading||almanacReading->date!=calendarSelected)almanacReading=ReadIslandAlmanac(calendarSelected);
            const bool sun=calendarSelected==today&&weather.available&&!weather.failed;
            DrawIslandAlmanacCard(*canvas,card,*almanacReading,sun?weather.sunrise:L"",sun?weather.sunset:L"",view.english,alpha);
            if(calendarSelected!=today)workspaceHits.push_back({{card.x+51,card.y+54,106,96},CalendarTodayHit,{}});
            workspaceHits.push_back({card,CalendarAreaHit,{}});
            return;
        }
        auto& c=*canvas;
        const float paneWidth=std::min(104.f,card.width*.35f),gridX=card.x+paneWidth+14,gridWidth=card.x+card.width-gridX;
        // Hover transitions follow the shared hit id; record changes here so
        // the fade starts from the frame on which the pointer moved.
        const int hoverNow=hoverHit>=CalendarDayHit&&hoverHit<CalendarAreaHit?hoverHit:-1;
        if(hoverNow!=calendarHover){calendarHoverBefore=calendarHover;calendarHover=hoverNow;calendarHoverAt=StartCalendarMotion();}
        // Left: the selected day, sliding sideways when the selection changes.
        c.PushClip({card.x,card.y,paneWidth+14,card.height});
        {
            const float t=Progress(dayMotion.start,DaySeconds),slide=SpringSettle(t),fade=EaseOut(t);
            const float shift=static_cast<float>(dayMotion.direction)*10;
            if(t<1)CalendarDayPane(dayMotion.from,card.x-shift*fade,card.y,paneWidth,(1-fade)*alpha);
            CalendarDayPane(calendarSelected,card.x+shift*(1-slide),card.y,paneWidth,fade*alpha);
        }
        c.PopClip();
        // Right: month header, navigation and the month grid.
        const float monthT=Progress(monthMotion.start,MonthSeconds),monthSlide=SpringSettle(monthT),monthFade=EaseOut(monthT);
        const float monthShift=static_cast<float>(monthMotion.direction)*22;
        c.PushClip({gridX,card.y,gridWidth-46,20});
        if(monthT<1)CalendarHeader(monthMotion.from.year,monthMotion.from.month,gridX,card.y,(1-monthFade)*alpha);
        CalendarHeader(calendarYear,calendarMonth,gridX,card.y,monthFade*alpha);
        c.PopClip();
        const bool away=calendarSelected!=today||calendarYear!=today.year||calendarMonth!=today.month;
        if(away!=calendarPill){calendarPill=away;calendarPillAt=StartCalendarMotion();}
        const float pillT=EaseOut(Progress(calendarPillAt,PillSeconds)),pillShown=calendarPill?pillT:1-pillT;
        const std::wstring todayLabel=view.english?L"Today":L"今天";
        const float pillWidth=c.MeasureText(todayLabel,9.5f,WidgetTextWeight::Semibold)+14;
        const float right=gridX+gridWidth;
        if(pillShown>.01f){
            const float scale=.8f+.2f*(calendarPill?SpringSettle(Progress(calendarPillAt,PillSeconds)):1.f);
            const float pw=pillWidth*scale,ph=18*scale,px=right-46-pillWidth+(pillWidth-pw)/2,py=card.y+1+(18-ph)/2;
            const float hover=CalendarHoverAlpha(CalendarTodayHit);
            c.Rounded({px,py,pw,ph},ph/2,CalendarRed,(.14f+.1f*hover)*pillShown*alpha);
            c.Text(todayLabel,{px,py,pw,ph},9.5f*scale,CalendarRed,pillShown*alpha,WidgetTextWeight::Semibold,WidgetTextAlign::Center);
            if(calendarPill)workspaceHits.push_back({{right-46-pillWidth,card.y,pillWidth,20},CalendarTodayHit,{}});
        }
        for(int step=0;step<2;++step){
            const int id=step?CalendarNextHit:CalendarPrevHit;
            const float cx=right-32+static_cast<float>(step)*22,cy=card.y+10;
            const float hover=CalendarHoverAlpha(id);
            if(hover>0)c.Ellipse({cx-10,cy-10,20,20},0xffffff,.1f*hover*alpha);
            const float dir=step?1.f:-1.f;
            c.Line(cx-2*dir,cy-4,cx+2*dir,cy,0xffffff,(.58f+.42f*hover)*alpha,1.6f);
            c.Line(cx+2*dir,cy,cx-2*dir,cy+4,0xffffff,(.58f+.42f*hover)*alpha,1.6f);
            workspaceHits.push_back({{cx-11,cy-11,22,22},id,{}});
        }
        static constexpr const wchar_t* zhWeek=L"一二三四五六日";
        static constexpr const wchar_t* enWeek=L"MTWTFSS";
        const float cellWidth=gridWidth/7;
        for(int day=0;day<7;++day)
            c.Text(std::wstring(1,(view.english?enWeek:zhWeek)[day]),{gridX+cellWidth*static_cast<float>(day),card.y+25,cellWidth,13},8.5f,
                0xffffff,.34f*alpha,WidgetTextWeight::Medium,WidgetTextAlign::Center);
        const WidgetRect area{gridX,card.y+40,gridWidth,card.height-40};
        c.PushClip(area);
        if(monthT<1){
            c.Offset(viewSlide-monthShift*monthFade,0);
            CalendarGrid(monthMotion.from.year,monthMotion.from.month,area,(1-monthFade)*alpha,false);
        }
        c.Offset(viewSlide+monthShift*(1-monthSlide),0);
        CalendarGrid(calendarYear,calendarMonth,area,monthFade*alpha,true);
        c.Offset(viewSlide,0);
        c.PopClip();
        workspaceHits.push_back({card,CalendarAreaHit,{}});
    }

void IslandWindow::Impl::EnsureTodoRows() {
        if(todoCacheValid)return;
        todoRows=todos.forDay?todos.forDay(today):std::vector<IslandTodo>{};
        std::stable_partition(todoRows.begin(),todoRows.end(),[](const auto& task){return !task.completed;});
        todoWritable=!todos.writable||todos.writable();
        todoCacheValid=true;
        const float limit=std::max(0.f,static_cast<float>(todoRows.size())*TodoRowHeight-(TodoListBottom-TodoListTop));
        todoScroll=std::clamp(todoScroll,0.f,limit);
    }

void IslandWindow::Impl::TodoCard(WidgetRect card, float alpha) {
        if(alpha<=.01f)return;
        auto& c=*canvas;
        const float x=card.x,y=card.y,w=card.width;
        EnsureTodoRows();
        const auto& rows = todoRows;
        const auto done=static_cast<std::size_t>(std::count_if(rows.begin(),rows.end(),[](const auto& task){return task.completed;}));
        const bool writable=todoWritable;
        const std::wstring title=view.english?L"Today":L"今天";
        const float titleWidth=c.MeasureText(title,13,WidgetTextWeight::Semibold);
        c.Text(title,{x,y,titleWidth+2,20},13,0xffffff,alpha,WidgetTextWeight::Semibold);
        const std::wstring summary=rows.empty()?std::wstring{}:std::to_wstring(rows.size()-done)+(view.english?L" open":L" 项待办");
        c.Text(summary,{x+titleWidth+8,y+1,100,20},10.5f,0xffffff,.42f*alpha,WidgetTextWeight::Medium);
        // Completion ring: grey track, green arc for the completed share.
        const float rx=x+w-9,ry=y+10;
        if(!rows.empty())c.AnnularSector(rx,ry,6.5f,8.5f,0,360,0xffffff,.12f*alpha);
        if(!rows.empty()&&done)c.AnnularSector(rx,ry,6.5f,8.5f,0,360.f*static_cast<float>(done)/static_cast<float>(rows.size()),Green,alpha);
        if(rows.empty()){
            c.AnnularSector(x+w/2,y+58,13,14.5f,0,360,0xffffff,.22f*alpha);
            c.Line(x+w/2-5,y+58,x+w/2-1.5f,y+61.5f,0xffffff,.45f*alpha,1.8f);
            c.Line(x+w/2-1.5f,y+61.5f,x+w/2+5.5f,y+54.5f,0xffffff,.45f*alpha,1.8f);
            c.Text(view.english?L"Nothing due today":L"今天没有待办",{x,y+80,w,18},12,0xffffff,.82f*alpha,WidgetTextWeight::Medium,WidgetTextAlign::Center);
        }
        const float footY=y+TodoListBottom;
        const WidgetRect viewport{x-6,y+TodoListTop,w+12,TodoListBottom-TodoListTop};
        c.PushClip(viewport);
        const auto first=static_cast<std::size_t>(todoScroll/TodoRowHeight);
        int slot=0;
        for(std::size_t row=first;row<rows.size();++row){
            const auto& task=rows[row];
            const float top=y+TodoListTop+static_cast<float>(row)*TodoRowHeight-todoScroll;
            if(top>=viewport.y+viewport.height)break;
            if(top+22<=viewport.y)continue;
            const int toggle=800+slot,edit=810+slot;
            const bool hot=hoverHit==toggle||hoverHit==edit;
            if(hot)c.Rounded({x-6,top-1,w+12,23},8,0xffffff,.07f*alpha);
            const std::uint32_t ring=task.color?task.color:0xffffff;
            const float cx=x+7,cy=top+10.5f;
            if(task.completed){
                c.AnnularSector(cx,cy,0,7,0,360,Green,alpha);
                c.Line(cx-3,cy,cx-.8f,cy+2.4f,0x0d2a1d,alpha,1.6f);
                c.Line(cx-.8f,cy+2.4f,cx+3.4f,cy-2.6f,0x0d2a1d,alpha,1.6f);
            }else{
                c.AnnularSector(cx,cy,5.6f,7,0,360,ring,(task.color?.95f:.5f)*alpha);
                if(hoverHit==toggle)c.AnnularSector(cx,cy,0,3,0,360,ring,.6f*alpha);
            }
            const float timeWidth=task.time.empty()?0:c.MeasureText(task.time,10,WidgetTextWeight::Medium)+8;
            const float textX=x+21,textWidth=std::max(1.f,w-21-timeWidth);
            const auto fitted=FitWeightedText(c,task.title,textWidth,11.5f,WidgetTextWeight::Medium);
            c.Text(fitted,{textX,top,textWidth,21},11.5f,0xffffff,(task.completed?.36f:.95f)*alpha,WidgetTextWeight::Medium);
            if(task.completed){
                const float strike=std::min(textWidth,c.MeasureText(fitted,11.5f,WidgetTextWeight::Medium));
                c.Line(textX,top+11,textX+strike,top+11,0xffffff,.36f*alpha,1);
            }
            if(timeWidth>0)c.Text(task.time,{x+w-timeWidth,top,timeWidth,21},10,0xffffff,(task.completed?.24f:.42f)*alpha,
                WidgetTextWeight::Medium,WidgetTextAlign::Right);
            if(writable&&slot<TodoVisibleHitSlots){
                const float hitTop=std::max(viewport.y,top-1),hitBottom=std::min(viewport.y+viewport.height,top+22);
                if(hitBottom>hitTop){
                    workspaceHits.push_back({{x-6,hitTop,22,hitBottom-hitTop},toggle,task});
                    workspaceHits.push_back({{x+16,hitTop,w-10,hitBottom-hitTop},edit,task});
                }
            }
            ++slot;
        }
        c.PopClip();
        if(writable){
            const std::wstring add=view.english?L"New":L"新待办";
            const float addWidth=c.MeasureText(add,10.5f,WidgetTextWeight::Semibold)+28;
            const float addX=rows.empty()?x+(w-addWidth)/2:x;
            c.Rounded({addX,footY,addWidth,20},10,0x5b7bea,(hoverHit==720?.34f:.22f)*alpha);
            c.Line(addX+10,footY+10,addX+16,footY+10,0xaebfff,alpha,1.5f);
            c.Line(addX+13,footY+7,addX+13,footY+13,0xaebfff,alpha,1.5f);
            c.Text(add,{addX+20,footY,addWidth-22,20},10.5f,0xaebfff,alpha,WidgetTextWeight::Semibold);
            workspaceHits.push_back({{addX,footY,addWidth,20},720,{}});
        }
    }

bool IslandWindow::Impl::ClockFlipShown()const {
        return expanded&&!notice&&!sampleRendering&&tuck.target<1&&
            page==IslandPage::Music&&display.clockStyle==IslandClockStyle::Flip&&
            dynamic_island::HasExpandedWidget(display.expandedWidgets,dynamic_island::ExpandedWidget::Clock)&&WidgetsShown();
    }

void IslandWindow::Impl::StopClockFlip() {clockFlip.Stop();PauseClockIfIdle();}

void IslandWindow::Impl::TickClockFlip() {
        const auto now=GetTickCount64();
        if(clockFlip.Observe(compactData.time,now,ClockFlipShown())){
            // A short-lived transition on the shared vblank clock; no idle polling.
            EnsureContentClock();
        }else if(!clockFlip.Active(now))PauseClockIfIdle();
    }

void IslandWindow::Impl::ClockCard(WidgetRect card, float alpha) {
        if(const auto style=DesktopClockStyle(display.clockStyle)){
            clock::Weather reading;
            if(clock::UsesWeather(*style)){
                reading.available=weather.available;reading.failed=weather.failed;reading.temperature=weather.temperature;
                reading.condition=weather.condition;
            }
            desktopCards.Clock(*canvas,card,*style,compactData.time,reading,CanvasDpi(),alpha);
            return;
        }
        const auto now=GetTickCount64();
        const bool flipping=ClockFlipShown()&&clockFlip.Active(now);
        DrawIslandClockCard(*canvas,card,compactData.time,view.english,display.clockStyle,alpha,
            flipping?&clockFlip.previous:nullptr,flipping?clockFlip.Progress(now):1.f);
    }

void IslandWindow::Impl::HorizontalCountdownCard(WidgetRect card, float alpha) {
        auto& c=*canvas;
        const float x=card.x,y=card.y,w=card.width,h=card.height;

        std::wstring count=L"—";
        std::wstring dateLabel=display.countdownCountUp?
            (view.english?L"Start date not set":L"未设置起始日"):
            (view.english?L"Target date not set":L"未设置目标日");
        std::wstring intervalLabel;
        if(display.countdownDate>0){
            if(const auto date=calendar::AddDays({1970,1,1},display.countdownDate)){
                const int delta=calendar::DaysSinceUnixEpoch(today)-display.countdownDate;
                const auto twoDigits=[](int value){return value<10?L"0"+std::to_wstring(value):std::to_wstring(value);};
                const auto displayDate=std::to_wstring(date->year)+L"-"+twoDigits(date->month)+L"-"+twoDigits(date->day);
                if(view.english){
                    dateLabel=(display.countdownCountUp?L"Start: ":L"Target: ")+displayDate;
                    if(display.countdownCountUp){
                        count=std::to_wstring(delta>=0?delta:-delta);
                        intervalLabel=delta>=0?count+L" days elapsed":count+L" days to start";
                    }else if(delta<=0){
                        count=std::to_wstring(-delta);intervalLabel=count+L" days remaining";
                    }else{count=L"0";intervalLabel=L"Target date reached";}
                }else{
                    constexpr wchar_t digits[]=L"〇一二三四五六七八九";
                    const auto chineseNumber=[&](int value){
                        if(value<10)return std::wstring(1,digits[value]);
                        return (value>=20?std::wstring(1,digits[value/10]):std::wstring{})+L"十"+
                            (value%10?std::wstring(1,digits[value%10]):std::wstring{});
                    };
                    std::wstring yearLabel;
                    for(const auto digit:std::to_wstring(date->year))yearLabel+=digits[digit-L'0'];
                    const auto dayLabel=date->day>20&&date->day<30?L"廿"+std::wstring(1,digits[date->day%10]):chineseNumber(date->day);
                    dateLabel=(display.countdownCountUp?L"起始日：":L"目标日：")+yearLabel+L"年"+
                        chineseNumber(date->month)+L"月"+dayLabel;
                    if(display.countdownCountUp){
                        count=std::to_wstring(delta>=0?delta:-delta);
                        intervalLabel=delta>=0?L"已经"+count+L"天":L"距离开始还有"+count+L"天";
                    }else if(delta<=0){
                        count=std::to_wstring(-delta);intervalLabel=L"还有"+count+L"天";
                    }else{count=L"0";intervalLabel=L"已到达目标日";}
                }
            }
        }
        const std::wstring title=display.countdownTitle.empty()?(view.english?L"Countdown":L"倒数日"):lume::text::Wide(display.countdownTitle);
        alpha*=display.countdownSolidAlpha/255.f;
        const auto tint=[&](unsigned white){
            const auto channel=[&](unsigned shift){return (((display.countdownSolidColor>>shift)&255)*(100-white)+255*white+50)/100;};
            return (channel(16)<<16)|(channel(8)<<8)|channel(0);
        };
        const auto background=tint(88),divider=tint(72);
        const auto color=display.countdownSolidColor;
        const auto brightest=std::max({(color>>16)&255,(color>>8)&255,color&255});
        const float shade=brightest>190?190.f/brightest:1.f;
        const auto ink=(static_cast<unsigned>(((color>>16)&255)*shade)<<16)|
            (static_cast<unsigned>(((color>>8)&255)*shade)<<8)|static_cast<unsigned>((color&255)*shade);
        c.Rounded(card,std::min(22.f,h*.16f),background,alpha);
        const float dividerX=x+w*.30f;
        c.Rounded({dividerX,y+h*.2f,1.5f,h*.6f},.75f,divider,alpha);
        const float numberWidth=dividerX-x-18.f;
        const float numberSize=std::min(54.f,numberWidth/(std::max<std::size_t>(1,count.size())*.62f));
        c.SerifText(count,{x+9,y+19,numberWidth,h*.52f},numberSize,ink,alpha,WidgetTextWeight::Bold,WidgetTextAlign::Center);
        c.Text(view.english?L"days":L"天",{x+9,y+h*.61f,numberWidth,22},13.f,ink,alpha,
            WidgetTextWeight::Medium,WidgetTextAlign::Center);

        const float detailX=dividerX+18.f;
        const float detailWidth=x+w-16.f-detailX;
        c.Text(FitWeightedText(c,title,detailWidth,20.f,WidgetTextWeight::Bold),
            {detailX,y+h*.20f,detailWidth,30},20.f,ink,alpha,WidgetTextWeight::Bold);
        c.Text(FitWeightedText(c,dateLabel,detailWidth,12.f,WidgetTextWeight::Normal),
            {detailX,y+h*.45f,detailWidth,22},12.f,ink,alpha*.8f,WidgetTextWeight::Normal);
        c.Text(FitWeightedText(c,intervalLabel,detailWidth,10.5f,WidgetTextWeight::Normal),
            {detailX,y+h*.65f,detailWidth,22},10.5f,ink,alpha*.8f,WidgetTextWeight::Normal);
    }

void IslandWindow::Impl::CountdownCard(WidgetRect card, float alpha) {
        if(display.countdownStyle!=IslandCountdownStyle::Standard){HorizontalCountdownCard(card,alpha);return;}
        auto& c=*canvas;
        const float x=card.x,y=card.y,w=card.width,h=card.height,header=32,footer=30;
        const float radius=std::clamp(std::max(22.f,std::min(w*.064705882353f,h*.061111111111f)),0.f,std::min(w,h)/2);
        // Draw each band once so translucent colors retain uniform opacity.
        if(c.PushClip({x,y,w,header})){
            c.Rounded(card,radius,display.countdownBackgroundColor,alpha*display.countdownBackgroundAlpha/255.f);c.PopClip();
        }
        if(c.PushClip({x,y+header,w,h-header-footer})){
            c.Rounded(card,radius,0xfafafa,alpha);c.PopClip();
        }
        if(c.PushClip({x,y+h-footer,w,footer})){
            c.Rounded(card,std::min(radius,footer*.5f),0xf4f3f1,alpha);c.PopClip();
        }
        const auto title=display.countdownTitle.empty()?std::wstring(view.english?L"Countdown":L"倒数日"):lume::text::Wide(display.countdownTitle);
        const auto background=display.countdownBackgroundColor;
        const auto headerInk=(((background>>16)&255)*299+((background>>8)&255)*587+(background&255)*114)>180000?0x262626u:0xffffffu;
        c.Text(FitWeightedText(c,title,w-16,15,WidgetTextWeight::Semibold),{x+8,y,w-16,header},15,headerInk,alpha,
            WidgetTextWeight::Semibold,WidgetTextAlign::Center);

        std::wstring number=L"—",dateLabel=view.english?L"Target: --":L"目标日：--";
        if(display.countdownDate>0){
            const auto target=calendar::AddDays({1970,1,1},display.countdownDate);
            if(target){
                const int days=display.countdownDate-calendar::DaysSinceUnixEpoch(today);
                number=std::to_wstring(std::max(0,days));
                dateLabel=(display.countdownCountUp?(view.english?L"Start: ":L"起始日："):
                    (view.english?L"Target: ":L"目标日："))+std::to_wstring(target->year)+L"-"+
                    std::to_wstring(target->month)+L"-"+std::to_wstring(target->day)+L" "+CalendarWeekday(*target);
                if(display.countdownCountUp){
                    const int delta=calendar::DaysSinceUnixEpoch(today)-display.countdownDate;
                    number=std::to_wstring(delta>=0?delta:-delta);
                }
                else number=std::to_wstring(std::max(0,display.countdownDate-calendar::DaysSinceUnixEpoch(today)));
            }
        }
        const float middleHeight=h-header-footer;
        const float numberBase=std::min(94.f,middleHeight*.83f);
        const float numberWidth=c.MeasureText(number,numberBase,WidgetTextWeight::Bold);
        const float numberSize=numberBase*std::min(1.f,(w-24)/std::max(1.f,numberWidth));
        c.Text(number,{x+12,y+header,w-24,middleHeight},numberSize,display.countdownTextColor,alpha*display.countdownTextAlpha/255.f,
            WidgetTextWeight::Bold,WidgetTextAlign::Center);
        c.Text(FitWeightedText(c,dateLabel,w-16,11.5f,WidgetTextWeight::Normal),{x+8,y+h-footer+4,w-16,footer-7},11.5f,0x929292,alpha,
            WidgetTextWeight::Normal,WidgetTextAlign::Center);
    }

int IslandWindow::Impl::WorkspaceEditAction(dynamic_island::ExpandedWidget widget) {
        return WorkspaceEditFirst+static_cast<int>(widget);
    }

bool IslandWindow::Impl::Inside(WidgetRect rect, float x, float y) {
        return x>=rect.x&&y>=rect.y&&x<rect.x+rect.width&&y<rect.y+rect.height;
    }

void IslandWindow::Impl::VinylCard(WidgetRect card, float alpha) {
        const bool square=display.musicStyle==IslandMusicStyle::Vinyl;
        const bool loaded=HasMedia();
        const auto& media=view.media;
        const float k=card.height/190.f;
        const auto r=[&](float x,float y,float w,float h){return WidgetRect{card.x+x*k,card.y+y*k,w*k,h*k};};
        const auto art=square?r(34,33,122,122):r(16,23,148,148);
        const auto position=pressed==SeekHit?seekPreview:std::max(0.,Position());
        const float progress=PositionKnown()&&media.duration>0?
            static_cast<float>(std::clamp(position/media.duration,0.,1.)):0.f;
        const bool seated=loaded&&media.playing;
        vinyl.SetSeated(seated);
        if(vinylMotion&&!sampleRendering){
            const auto now=GetTickCount64();
            if(vinylAt)vinyl.Advance(static_cast<float>(std::min<ULONGLONG>(now-vinylAt,120))/1000.f);
            vinylAt=now;
        } else vinyl.Snap(seated);
        auto& c=*canvas;
        DrawVinylRecord(c,art,k,{cover,progress,vinyl.Degrees(),square,loaded,seated,
            vinyl.ArmPhase(),vinyl.JitterDeg()},alpha);
        const auto text=[&](const std::wstring& value,WidgetRect area,float size,float opacity,bool bold){
            const auto weight=bold?WidgetTextWeight::Semibold:WidgetTextWeight::Medium;
            c.Text(FitWeightedText(c,value,area.width,size*k,weight),area,size*k,0xffffff,alpha*opacity,weight,
                square?WidgetTextAlign::Center:WidgetTextAlign::Left);
        };
        text(loaded?media.title:view.english?L"Nothing playing":L"暂无播放",
             square?r(12,156,166,18):r(184,29,197,25),square?12.f:16.f,1,true);
        if(!loaded)return;
        const auto caption=square?r(12,174,166,14):r(184,56,197,17);
        if(square&&ShowLyric())Lyric(caption,10*k,0xffffff,.9f*alpha);
        else text(media.artist,caption,11,.68f,false);
        if(square){
            const auto labels=TimelineLabels(media.percentage,PositionKnown(),position,media.duration);
            const auto total=TimelineLabels(media.percentage,false,0,media.duration).remaining;
            const auto time=r(38,13,114,17);
            seekBand=time;
            if(hoverHit==SeekHit||pressed==SeekHit)c.Rounded(time,5*k,0xffffff,.10f*alpha);
            text(media.percentage||media.duration<=0?labels.elapsed:labels.elapsed+L" / "+total,time,11,.88f,false);
        }else{
            const auto lyric=r(184,75,197,18);
            if(ShowLyric())Lyric(lyric,11*k,0xffffff,.9f*alpha);
            else text(view.english?L"No lyrics":L"暂无歌词",lyric,11,.47f,false);
            Timeline(r(232,111,104,3),alpha,true);
        }
        const bool show=!square||hoverHit==VinylAreaHit||(hoverHit>=1&&hoverHit<=3)||(pressed>=1&&pressed<=3);
        if(square&&show)c.Rounded(r(46,78,98,34),17*k,0x090b0e,.76f*alpha);
        for(int id=1;id<=3;++id){
            const float center=square?65.f+(id-1)*30.f:211.f+(id-1)*57.f;
            const auto button=r(center-(square?15.f:22.f),square?79.f:133.f,square?30.f:44.f,32);
            if(show)Control(id,button.x+button.width/2,button.y+button.height/2,alpha,k*(square?.72f:1.f));
            workspaceHits.push_back({button,id,{}});
        }
        if(square)workspaceHits.push_back({art,VinylAreaHit,{}});
    }

void IslandWindow::Impl::WorkspaceView(float w, float, float alpha, float reveal) {
        workspaceHits.clear();
        workspaceWidgets.clear();
        if(alpha<=.01f)return;
        using W=dynamic_island::ExpandedWidget;
        auto& c=*canvas;
        float itemAlpha=alpha;
        const auto text=[&](const std::wstring& value,WidgetRect r,float size=12,std::uint32_t color=0xffffff,float opacity=1.f){
            c.Text(FitWeightedText(c,value,r.width,size,WidgetTextWeight::Medium),r,size,color,itemAlpha*opacity,WidgetTextWeight::Medium);
        };
        const float naturalWidth=WorkspaceNaturalWidth();
        // Lay out the cards once at their settled fit. Scaling every glyph by
        // the width spring made icons and text repeatedly shrink/grow during
        // the shell's bounce, with a fresh raster on every animation frame.
        const float layoutWidth=WorkspaceSize().width;
        const float panelScale=LayoutScale(true);
        const float rowScale=panelScale*std::max(.01f,std::min(1.f,layoutWidth/naturalWidth));
        const float savedSlide=viewSlide;
        // Place() centers integer-pixel HWND widths. Mirror that arithmetic so
        // a one-pixel change in the shell cannot shift the stationary content
        // by half a pixel and alternate its antialiasing from frame to frame.
        const float centered=CenterOffset(w,layoutWidth,true);
        viewSlide=(savedSlide+centered)/rowScale;
        c.Scale(rowScale);c.Offset(viewSlide,0);
        if(display.expandedWidgets.empty()){
            text(view.english?L"No enabled widgets":L"暂无启用的组件",{24,90,layoutWidth-48,26},16);
            text(view.english?L"Enable music in island settings":L"可在灵动岛设置中启用音乐",{24,122,layoutWidth-48,22},12,0xa1a1a6);
        }
        float nextX=WorkspacePad;
        const std::size_t count=display.expandedWidgets.size();
        const float spread=std::min(.36f,.09f*static_cast<float>(count>1?count-1:0));
        for(std::size_t index=0;index<count;++index){
            const float delay=count>1?spread*static_cast<float>(index)/static_cast<float>(count-1):0.f;
            const float local=std::clamp((reveal-delay)/std::max(.35f,1.f-spread),0.f,1.f);
            const float itemReveal=EaseOut(local);
            itemAlpha=alpha*itemReveal;
            const auto kind=display.expandedWidgets[index];
            const float cardWidth=WidgetWidth(kind),cardHeight=WidgetHeight(kind),x=nextX,
                y=WorkspaceTop*panelScale/rowScale+(WorkspaceHeight()-cardHeight)/2-(1.f-itemReveal)*6.f;
            nextX+=cardWidth+WorkspaceGap;
            const WidgetRect card{x,y,cardWidth,cardHeight};
            workspaceWidgets.push_back({card,kind});
            if(kind==W::Countdown){CountdownCard(card,itemAlpha);continue;}
            if(kind==W::CalendarWeather){CalendarCard(card,itemAlpha);continue;}
            if(kind==W::Clock){ClockCard(card,itemAlpha);continue;}
            if(kind==W::Music&&display.musicStyle!=IslandMusicStyle::Standard){VinylCard(card,itemAlpha);continue;}
            if(kind==W::System){
                c.Offset(viewSlide+x,y);
                PerformanceLook look;look.style=2;
                DrawPerformance(c,cardWidth,cardHeight,performanceSample,false,itemAlpha,look);
                c.Offset(viewSlide,0);
                continue;
            }
            c.PushClip(card);
            const float inner=cardWidth-24,cx=x+cardWidth/2;
            if(kind==W::Music){
                if(HasMedia()){
                    FadeImage(cover,{x,y+4,52,52},11,itemAlpha);
                    c.Text(FitWeightedText(c,view.media.title,cardWidth-64,13,WidgetTextWeight::Semibold),{x+64,y+11,cardWidth-64,20},13,
                        0xffffff,itemAlpha,WidgetTextWeight::Semibold);
                    if(ShowLyric())Lyric({x+64,y+33,cardWidth-64,18},11,0xe5e5ea,itemAlpha);
                    else text(view.media.artist,{x+64,y+33,cardWidth-64,18},11,0xffffff,.58f);
                    Timeline({x+38,y+85,cardWidth-76,3},itemAlpha,true);
                    for(int id=1;id<=3;++id){
                        const float at=cx+static_cast<float>(id-2)*56;
                        Control(id,at,y+124,itemAlpha);
                        workspaceHits.push_back({{at-20,y+106,40,36},id,{}});
                    }
                }else{
                    c.AnnularSector(cx,y+46,0,23,0,360,0xffffff,.07f*itemAlpha);
                    c.Line(cx+4,y+32,cx+4,y+54,0xffffff,.7f*itemAlpha,2);
                    c.Line(cx+4,y+32,cx+12,y+36,0xffffff,.7f*itemAlpha,2);
                    c.AnnularSector(cx,y+55,0,5,0,360,0xffffff,.7f*itemAlpha);
                    c.Text(view.english?L"Nothing playing":L"暂无播放内容",{x,y+86,cardWidth,20},13,0xffffff,itemAlpha,
                        WidgetTextWeight::Semibold,WidgetTextAlign::Center);
                    c.Text(view.english?L"Play a song to begin":L"播放音乐后显示控制",{x,y+109,cardWidth,18},11,0xffffff,.45f*itemAlpha,
                        WidgetTextWeight::Normal,WidgetTextAlign::Center);
                }
            }else if(kind==W::Focus){
                c.Text(Duration(view.focusing?view.remaining:view.finished?0:1500),{x+10,y+23,cardWidth-20,30},24,0xffffff,itemAlpha,WidgetTextWeight::Bold,WidgetTextAlign::Center);
                text(view.focusing?(view.english?L"in focus":L"专注中"):view.finished?(view.english?L"well done":L"专注完成"):(view.english?L"a little focus":L"一段专注"),
                    {x+13,y+53,inner,17},9,0xe9a16b,.9f);
                const float progress=view.focusing?static_cast<float>(view.remaining)/1500.f:view.finished?0.f:1.f;
                const float arm=cardWidth-36,angle=(-18-24*(1-progress))*3.14159265f/180;
                const float pivotX=x+17,pivotY=y+112;
                c.Line(pivotX,pivotY,x+cardWidth-15,pivotY+2,0xb57e4d,.5f*itemAlpha,2);
                c.Line(pivotX,pivotY,pivotX+std::cos(angle)*arm,pivotY+std::sin(angle)*arm,0xe8b885,.85f*itemAlpha,2);
                c.AnnularSector(pivotX,pivotY,0,4,0,360,0xe2b36f,itemAlpha);
                c.AnnularSector(pivotX+std::cos(angle)*arm,pivotY+std::sin(angle)*arm,0,2.5f,0,360,0xffd6ad,itemAlpha);
                const int action=view.focusing?701:700;
                const WidgetRect control{x+12,y+128,inner,26};
                if(hoverHit==action)c.Rounded(control,13,0xffffff,.07f*itemAlpha);
                if(view.focusing)c.Rounded({cx-5,y+136,10,10},2,0xffffff,.85f*itemAlpha);
                else Triangle(c,cx,y+141,10,12,false,.9f*itemAlpha);
                workspaceHits.push_back({control,action,{}});
            }else if(kind==W::Todos){c.PopClip();TodoCard(card,itemAlpha);continue;
            }
            c.PopClip();
        }
        MapTimeline(rowScale,savedSlide+centered,0);
        for(auto& hit:workspaceHits){
            hit.rect.x=hit.rect.x*rowScale+savedSlide+centered;hit.rect.y*=rowScale;
            hit.rect.width*=rowScale;hit.rect.height*=rowScale;
        }
        for(auto& hit:workspaceWidgets){
            hit.rect.x=hit.rect.x*rowScale+savedSlide+centered;hit.rect.y*=rowScale;
            hit.rect.width*=rowScale;hit.rect.height*=rowScale;
        }
        viewSlide=savedSlide;c.Scale(1);c.Offset(savedSlide,0);
    }

void IslandWindow::Impl::VoiceBars(float x, float cy, float alpha, bool wide) {
        if (!notice || !notice->audioLevel) return;
        const float reading = notice->audioLevel();
        const float level = std::isfinite(reading) ? std::clamp(reading, 0.f, 1.f) : 0.f;
        constexpr float gains[]{.55f, 1.f, .78f, .42f, .82f, .61f, .95f, .5f, .88f, .58f};
        constexpr std::uint32_t colors[]{0x9bdfbd,0xbbe9cf,0xccebdc,0xe2eee5,0xdaf0e4,
            0xf4f0dc,0xf0dfce,0xf2d4b9,0xf4c9aa,0xe7bb9a};
        for (unsigned bar = 0; bar < (wide ? 10u : 4u); ++bar) {
            const float barHeight = 3.f + 25.f * level * gains[bar];
            canvas->Rounded({x + static_cast<float>(bar) * (wide ? 4.f : 5.f), cy - barHeight / 2, wide ? 2.5f : 3.f, barHeight},
                1.25f, wide ? colors[bar] : 0x83e6c5, .92f * alpha);
        }
    }

void IslandWindow::Impl::NoticeView(float w, float h, float alpha) {
        if (!notice || alpha <= .01f) return;
        auto& c = *canvas;
        const float cy = h / 2;
        if (notice->transient && notice->voiceCaption) {
            if (!notice->icon || !c.ImageBitmap(notice->icon, {18, cy - 22, 44, 44}, alpha))
                c.AnnularSector(40, cy, 0, 22, 0, 360, 0x83e6c5, alpha);
            constexpr float left = 76;
            const float textWidth = std::max(0.f, w - left - 74);
            c.Text(FitWeightedText(c, notice->time, textWidth, 11.5f, WidgetTextWeight::Normal),
                {left, cy - 21, textWidth, 16}, 11.5f, 0xffffff, .55f * alpha);
            const auto caption = notice->voiceCaption();
            const float size = caption.size() == 1 ? 20.f : 15.f;
            c.Text(FitWeightedText(c, caption, textWidth, size, WidgetTextWeight::Normal),
                {left, cy - 4, textWidth, 25}, size, 0xffffff, alpha, WidgetTextWeight::Normal);
            VoiceBars(w - 57, cy, alpha, true);
            return;
        }
        const bool update = notice->update;
        if (update) {
            c.Rounded({17, cy - 17, 34, 34}, 10, 0x546ff9, .75f * alpha);
            c.ImageResource(IslandMarkResource, {25, cy - 9, 18, 18});
            c.Line(w - 23, cy - 4, w - 19, cy, 0xffffff, .75f * alpha, 1.5f);
            c.Line(w - 19, cy, w - 23, cy + 4, 0xffffff, .75f * alpha, 1.5f);
        // Bundled icons retain their own transparent silhouette. Todo notices
        // and unavailable assets keep the existing bell fallback.
        } else if (!notice->transient || !notice->icon || !c.ImageBitmap(notice->icon, {17, cy - 17, 34, 34}, alpha)) {
            c.AnnularSector(34, cy, 0, 17, 0, 360, 0xff9f0a, alpha);
            c.AnnularSector(34, cy - 1.5f, 4.2f, 6.2f, -90, 180, 0xffffff, alpha);
            c.Rounded({27.8f, cy - 1.5f, 12.4f, 6}, 1.5f, 0xffffff, alpha);
            c.Rounded({26, cy + 3.5f, 16, 2}, 1, 0xffffff, alpha);
            c.AnnularSector(34, cy + 7.2f, 0, 1.8f, 0, 360, 0xffffff, alpha);
        }
        const bool voice = notice->transient && static_cast<bool>(notice->audioLevel);
        if (voice) {
            // Use the voice's current PCM envelope, not the music player's
            // transport state or a clock-driven imitation of an audio signal.
            VoiceBars(61, cy, alpha);
        }
        const float left = voice ? 90.f : 62.f, right = w - (update ? 42.f : 20.f);
        const auto heading = notice->transient ? notice->time :
            (view.english ? L"To-do reminder" : L"待办提醒") + (notice->time.empty() ? std::wstring{} : L" · " + notice->time);
        c.Text(FitWeightedText(c, heading, right - left, 11.5f, WidgetTextWeight::Normal), {left, cy - 21, right - left, 16}, 11.5f,
               0xffffff, .55f * alpha);
        c.Text(FitWeightedText(c, notice->title, right - left, 14.5f, WidgetTextWeight::Semibold), {left, cy - 4, right - left, 22}, 14.5f,
               0xffffff, alpha, WidgetTextWeight::Semibold);
    }

float IslandWindow::Impl::NotificationViewportHeight() const {
        return PageHeight - 80;
    }

void IslandWindow::Impl::NotificationDetailView(float w, float h, float alpha) {
        if (!notice || alpha <= .01f) return;
        auto& c = *canvas;
        if (!notice->icon || !c.ImageBitmap(notice->icon, {20, 18, 28, 28}, alpha))
            c.AnnularSector(34, 32, 0, 13, 0, 360, 0xff9f0a, alpha);
        const bool voice = static_cast<bool>(notice->audioLevel);
        if (voice) VoiceBars(58, 32, alpha);
        const float headingX = voice ? 86.f : 58.f;
        c.Text(view.english ? L"Notification" : L"通知详情", {headingX, 21, w - headingX - 58, 22}, 12,
               0xffffff, .55f * alpha);
        const float closeX = w - 42;
        c.Rounded({closeX, 18, 26, 26}, 13, 0xffffff, (hoverHit == 410 ? .16f : .08f) * alpha);
        c.Line(closeX + 9, 27, closeX + 17, 35, 0xffffff, .7f * alpha, 1.5f);
        c.Line(closeX + 17, 27, closeX + 9, 35, 0xffffff, .7f * alpha, 1.5f);
        // Keep one final-width layout throughout the spring animation, so
        // glyphs do not reflow or create new text layouts on every frame.
        constexpr float textWidth = PageWidth - 40;
        const float titleHeight = c.MeasureWrappedText(notice->time, textWidth, 17, WidgetTextWeight::Semibold);
        const float bodyHeight = c.MeasureWrappedText(notice->title, textWidth, 14);
        notificationContentHeight = titleHeight + (notice->title.empty() ? 0.f : 8.f + bodyHeight);
        const float viewportHeight = NotificationViewportHeight();
        const float limit = std::max(0.f, notificationContentHeight - viewportHeight);
        notificationScroll = std::clamp(notificationScroll, 0.f, limit);
        c.PushClip({20, 60, std::max(0.f, w - 40), std::min(viewportHeight, std::max(0.f, h - 80))});
        c.WrappedText(notice->time, {20, 60 - notificationScroll, textWidth, titleHeight}, 17,
                      0xffffff, alpha, WidgetTextWeight::Semibold);
        c.WrappedText(notice->title, {20, 68 + titleHeight - notificationScroll, textWidth, bodyHeight}, 14,
                      0xffffff, .82f * alpha);
        c.PopClip();
        if (limit > 0) {
            const float thumb = std::max(16.f, viewportHeight * viewportHeight / notificationContentHeight);
            c.Rounded({w - 10, 60, 3, viewportHeight}, 1.5f, 0xffffff, .08f * alpha);
            c.Rounded({w - 10, 60 + (viewportHeight - thumb) * notificationScroll / limit, 3, thumb},
                      1.5f, 0xffffff, .4f * alpha);
        }
    }

void IslandWindow::Impl::OpenNotificationDetail() {
        if (!notice || !notice->transient || notice->activate || notice->voiceCaption || notificationDetail) return;
        notificationDetail = true;
        notificationScroll = notificationContentHeight = 0;
        // Preserve the capsule's existing delivery timer and hover grace period.
        // Opening the reminder does not create another delivery or history entry.
        Expand(true);
    }

bool IslandWindow::Impl::ShowNotice(const std::string& id, const std::wstring& title, const std::wstring& time, std::function<void()> shown) {
        // In the desktop layer windows may cover the island, so the reminder
        // would count as delivered unseen; the normal popup takes it instead.
        if (!hwnd || suppressed || window_layer::Suppressed(hwnd)) return false;
        if(window_layer::enabled && window_layer::ReadContext().foreignForeground)return false;
        const bool waiting = notice && (notice->transient || notice->id != id);
        if (waiting && queued.size() >= static_cast<std::size_t>(MaxReminders)) return false;
        copyFeedback=false;copiedHit=-1;KillTimer(hwnd,CopyFeedbackTimer);
        homeSelectedExplicitly=false;
        const Notice next{id, title, time, false, {}, 0, {}};
        reminders.erase(std::remove_if(reminders.begin(), reminders.end(), [&](const Notice& n) { return n.id == id; }), reminders.end());
        reminders.insert(reminders.begin(), next);
        if (reminders.size() > static_cast<std::size_t>(MaxReminders)) reminders.resize(static_cast<std::size_t>(MaxReminders));
        // Several reminders due together are shown one after another.
        if (waiting) {
            queued.push_back(next);
            queued.back().shown = std::move(shown);
            return true;
        }
        notice = next;
        notice->shown = std::move(shown);
        if (expanded) Expand(false);
        ArmNotice();
        return true;
    }

const char* IslandWindow::Impl::NotificationBlockReason() const {
        if (!hwnd || !prefs.enabled) return "stopped";
        if (suppressed || window_layer::Suppressed(hwnd)) return "suppressed";
        MONITORINFO monitor{sizeof(monitor)}; RECT area{};
        if(ReadMonitor(monitor))area=monitor.rcWork;else GetWindowRect(hwnd,&area);
        // Use the target screen, including while the idle capsule is tucked
        // above its edge. Global BUSY can describe a different monitor.
        const bool protectedOnTarget=window_layer::Protected(area,window_layer::ReadContext(),true);
        if(protectedOnTarget)return "fullscreen";
        if(notificationAllowed)return notificationAllowed()?"ready":"unavailable";
        const auto desktop=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
        if(!desktop)return "locked";
        wchar_t name[80]{};DWORD bytes=0;
        const bool present=GetUserObjectInformationW(desktop,UOI_NAME,name,sizeof(name),&bytes)&&_wcsicmp(name,L"Default")==0;
        CloseDesktop(desktop);
        if(!present)return "locked";
        QUERY_USER_NOTIFICATION_STATE state=QUNS_NOT_PRESENT;
        if(FAILED(SHQueryUserNotificationState(&state)))return "system-unavailable";
        if(AllowIslandNotificationState(state,protectedOnTarget))return "ready";
        switch(state){
        case QUNS_NOT_PRESENT:return "not-present";
        case QUNS_RUNNING_D3D_FULL_SCREEN:return "exclusive-fullscreen";
        case QUNS_PRESENTATION_MODE:return "presentation";
        case QUNS_QUIET_TIME:return "quiet-time";
        default:return "system-unavailable";
        }
    }

bool IslandWindow::Impl::NotificationsAllowed() const {
        const auto* reason=NotificationBlockReason();
        if(notificationDisplayStatus!=reason){
            notificationDisplayStatus=reason;
            diag::Log("island-notifications",std::string("display-gate=")+reason);
        }
        return notificationDisplayStatus=="ready";
    }

void IslandWindow::Impl::SyncNoticeLayer() {
        const bool next = copyFeedback || (notice && notice->transient);
        if (transientLayer == next) return;
        transientLayer = next;
        if (!hwnd) return;
        window_layer::ConfigureIsland(hwnd, AboveApplications(), transientLayer || display.hideFullscreen);
        if (AboveApplications()) {
            RemovePropW(hwnd, lume::window_ids::DesktopWidgetProp);
            desktop_level::Forget(hwnd);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        } else {
            SetPropW(hwnd, lume::window_ids::DesktopWidgetProp, reinterpret_cast<HANDLE>(1));
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            desktop_level::Place(hwnd, false);
        }
    }

void IslandWindow::Impl::ArmNotice() {
        copyFeedback=false;copiedHit=-1;KillTimer(hwnd,CopyFeedbackTimer);
        SyncNoticeLayer();
        if (!notice || !hwnd) return;
        const UINT duration = notice->transient ? notice->durationMs : NoticeMilliseconds;
        SetTimer(hwnd, NoticeTimer, duration, nullptr);
        PresentNotice(true);
        Activity(duration);
        Animate();
        if(notice&&notice->transient)diag::Log("island-notifications","capsule-start type="+
            (notice->coalesceKey.empty()?std::string("reminder"):notice->coalesceKey)+" durationMs="+std::to_string(duration));
        if (notice) {
            auto shown = std::exchange(notice->shown, {});
            if (shown) shown();
        }
    }

void IslandWindow::Impl::PresentNotice(bool present) {
        if (!notice || !notice->transient || notice->presentationActive == present) return;
        notice->presentationActive = present;
        if (notice->presented) notice->presented(present);
        Pulse();
    }

bool IslandWindow::Impl::ShowNotification(const IslandNotification& value) {
        if (!NotificationsAllowed() || value.id.empty() || value.id.size() > 256 || value.title.empty()) return false;
        if (value.requireImmediate && notice) return false;
        if(value.coalesceKey.size()>32)return false;
        Notice next{};
        next.id = value.id;
        // Notice::time is the small heading and Notice::title is the main
        // line. Keep an app/contact title above the message body.
        next.title = value.body.substr(0, 512);
        next.time = value.title.substr(0, 128);
        next.transient = true;
        next.activate = value.activate;
        next.expiresAt = GetTickCount64() + 60000;
        next.icon = notificationIcons.Load(value.icon);
        next.coalesceKey = value.coalesceKey;
        next.durationMs = std::clamp(value.durationMs, 1000u, 60000u);
        next.presented = value.presented;
        next.audioLevel = value.audioLevel;
        next.audioPlaying = value.audioPlaying;
        next.voiceCaption = value.voiceCaption;
        next.shown = value.shown;
        next.update = value.icon == "update";
        if (value.immediate && (!notice || notice->id != next.id)) {
            // Timed voice reminders show at their scheduled instant. Preserve
            // ordinary content to resume afterwards, without replaying a voice.
            if (notice) {
                PresentNotice(false);
                if (!notice->presented && queued.size() < static_cast<std::size_t>(MaxReminders))
                    queued.push_front(*notice);
                notice.reset();
            }
            notificationDetail = false;
            notificationScroll = notificationContentHeight = 0;
            notice = std::move(next);
            if (expanded) Expand(false);
            ArmNotice();
            return true;
        }
        const auto sameGroup=[&](const Notice& item){return item.transient&&!next.coalesceKey.empty()&&item.coalesceKey==next.coalesceKey;};
        if(notice&&sameGroup(*notice)&&!notificationDetail){
            queued.erase(std::remove_if(queued.begin(),queued.end(),sameGroup),queued.end());
            PresentNotice(false);
            notice=std::move(next);ArmNotice();return true;
        }
        const auto group=std::find_if(queued.begin(),queued.end(),sameGroup);
        if(group!=queued.end()){*group=std::move(next);return true;}
        if (notice && notice->transient && notice->id == next.id) {
            next.expiresAt = notice->expiresAt;
            // Refreshing text for the same visible notice retains its lease.
            next.presented = notice->presented;
            next.presentationActive = notice->presentationActive;
            next.audioLevel = notice->audioLevel;
            next.audioPlaying = notice->audioPlaying;
            next.voiceCaption = notice->voiceCaption;
            notice = std::move(next); Place(); return true;
        }
        const auto duplicate = std::find_if(queued.begin(), queued.end(), [&](const Notice& item) {
            return item.transient && item.id == next.id;
        });
        if (duplicate != queued.end()) {
            next.expiresAt = duplicate->expiresAt; *duplicate = std::move(next); return true;
        }
        if (notice) {
            if (queued.size() >= static_cast<std::size_t>(MaxReminders)) return false;
            queued.push_back(std::move(next)); return true;
        }
        notice = std::move(next);
        if (expanded) Expand(false);
        ArmNotice();
        return notice && notice->transient;
    }

void IslandWindow::Impl::ClearNotifications() {
        queued.erase(std::remove_if(queued.begin(), queued.end(), [](const Notice& item) { return item.transient; }), queued.end());
        if (notice && notice->transient) DismissNotice();
    }

void IslandWindow::Impl::DismissNotice(bool all) {
        if (!notice) return;
        PresentNotice(false);
        if (notificationDetail) {
            notificationDetail = false;
            notificationScroll = notificationContentHeight = 0;
            Expand(false);
        }
        if(notice->transient)diag::Log("island-notifications","capsule-end type="+
            (notice->coalesceKey.empty()?std::string("reminder"):notice->coalesceKey));
        notice.reset();
        if (hwnd) KillTimer(hwnd, NoticeTimer);
        if (all) queued.clear();
        while (!queued.empty() && queued.front().transient &&
               (queued.front().expiresAt <= GetTickCount64() || !NotificationsAllowed())) queued.pop_front();
        if (!queued.empty() && hwnd && !suppressed) {
            notice = queued.front();
            queued.pop_front();
            ArmNotice();
            return;
        }
        SyncNoticeLayer();
        Activity(LeaveDelay);
        Animate();
    }

std::vector<IslandPage> IslandWindow::Impl::Pages() const {
        std::vector<IslandPage> pages;
        pages.push_back(IslandPage::Music);
        if(tools->clipboardEnabled)pages.push_back(IslandPage::Clipboard);
        if(tools->stashEnabled)pages.push_back(IslandPage::Files);
        if (history) pages.push_back(IslandPage::History);
        if (!reminders.empty()) pages.push_back(IslandPage::Reminder);
        return pages;
    }

void IslandWindow::Impl::Dots(float w, float h, float alpha) {
        const auto pages = Pages();
        if (reminders.empty() || pages.size() < 2 || alpha <= .01f) return;
        // Pages run left to right, so the dots do too.
        float x = w / 2 - (static_cast<float>(pages.size()) * 10 + 6) / 2;
        for (std::size_t i = 0; i < pages.size(); ++i) {
            const bool current = pages[i] == page;
            const float dot = current ? 14.f : 5.f;
            canvas->Rounded({x, h - 9, dot, 5}, 2.5f, 0xffffff, alpha * (current ? .85f : .3f));
            x += dot + 5;
        }
    }

float IslandWindow::Impl::HistoryScrollLimit() const {
        if (!history || history->empty()) return 0;
        const float contentHeight = static_cast<float>(history->size() - 1) * HistoryRowStep + HistoryRowHeight;
        return std::max(0.f, contentHeight - (HistoryHeight - HistoryTop - HistoryBottom));
    }

const IslandHistoryEntry* IslandWindow::Impl::HistoryEntry(std::uint64_t id) const {
        if (!history || !id) return nullptr;
        const auto found = std::find_if(history->begin(), history->end(),
            [id](const auto& row) { return row.id == id; });
        return found == history->end() ? nullptr : &*found;
    }

void IslandWindow::Impl::SetHistoryDetail(std::uint64_t id) {
        historyDetail = id;
        historyDetailScroll = historyDetailHeight = 0;
        historyActions.clear();
        pressed = hoverHit = -1;
    }

float IslandWindow::Impl::HistoryDetailLimit() const {
        return std::max(0.f, historyDetailHeight - (HistoryHeight - HistoryTop - HistoryBottom));
    }

void IslandWindow::Impl::DrawHistoryIcon(const IslandHistoryEntry& entry, float x, float y, float alpha) {
        auto& c = *canvas;
        if (const auto iconBitmap = notificationIcons.Load(entry.icon);
            iconBitmap && c.ImageBitmap(iconBitmap, {x, y, 26, 26}, alpha)) return;

        constexpr std::uint32_t ink = 0xffffff;
        const auto line = [&](float x1, float y1, float x2, float y2) {
            c.Line(x + x1, y + y1, x + x2, y + y2, ink, .92f * alpha, 1.4f);
        };
        const auto key = std::string_view(entry.icon);
        const bool update = entry.update || key == "update";
        const auto background = update ? 0x5472ed : key == "todo" ? 0x2f8c6a :
            key == "pomodoro" ? 0xc04d53 : key == "countdown" ? 0x8264a5 : 0x6e778d;
        c.Rounded({x, y, 26, 26}, 7, background, .75f * alpha);
        if (update) {
            line(13, 18, 13, 7); line(9, 11, 13, 7); line(13, 7, 17, 11);
        } else if (key == "todo") {
            line(7, 13, 11, 17); line(11, 17, 19, 9);
        } else if (key == "pomodoro") {
            c.AnnularSector(x + 13, y + 13, 5.5f, 7, 0, 360, ink, .92f * alpha);
            line(13, 10, 13, 13); line(13, 13, 16, 13);
        } else if (key == "countdown") {
            c.Rounded({x + 7, y + 8, 12, 11}, 2, ink, .23f * alpha);
            line(8, 11, 18, 11); line(10, 7, 10, 10); line(16, 7, 16, 10);
            line(11, 15, 15, 15);
        } else {
            c.Rounded({x + 9, y + 7, 8, 10}, 4, ink, .92f * alpha);
            line(8, 16, 18, 16); line(12, 19, 14, 19);
        }
    }

void IslandWindow::Impl::HistoryDetailView(const IslandHistoryEntry& entry, float w, float h, float alpha) {
        auto& c = *canvas;
        const WidgetRect back{16, 34, 24, 24};
        c.Rounded(back, 6, 0xffffff, (hoverHit == HistoryBackHit ? .16f : .07f) * alpha);
        c.Line(31, 41, 26, 46, 0xffffff, .86f * alpha, 1.4f);
        c.Line(26, 46, 31, 51, 0xffffff, .86f * alpha, 1.4f);
        DrawHistoryIcon(entry, 46, 33, alpha);
        const float timeWidth = std::min(132.f, w * .38f);
        const float sourceWidth = std::max(1.f, w - 100 - timeWidth);
        c.Text(FitWeightedText(c, entry.source, sourceWidth, 14, WidgetTextWeight::Semibold),
               {78, 34, sourceWidth, 24}, 14, 0xffffff, .94f * alpha, WidgetTextWeight::Semibold);
        c.Text(FitWeightedText(c, entry.time, timeWidth, 10.5f, WidgetTextWeight::Normal),
               {w - 20 - timeWidth, 34, timeWidth, 24}, 10.5f, 0xffffff, .55f * alpha,
               WidgetTextWeight::Normal, WidgetTextAlign::Right);
        const WidgetRect viewport{20, HistoryTop, w - 40, std::max(0.f, h - HistoryTop - HistoryBottom)};
        if (!c.PushClip(viewport)) return;
        const float textWidth = viewport.width - 8;
        const float titleHeight = c.MeasureWrappedText(entry.title, textWidth, 16, WidgetTextWeight::Semibold);
        const float bodyHeight = entry.body.empty() ? 0.f : c.MeasureWrappedText(entry.body, textWidth, 13);
        historyDetailHeight = titleHeight + (bodyHeight ? 8 + bodyHeight : 0.f);
        const float limit = HistoryDetailLimit();
        historyDetailScroll = std::clamp(historyDetailScroll, 0.f, limit);
        const float top = HistoryTop - historyDetailScroll;
        c.WrappedText(entry.title, {20, top, textWidth, titleHeight}, 16, 0xffffff, alpha,
                      WidgetTextWeight::Semibold);
        if (bodyHeight)
            c.WrappedText(entry.body, {20, top + titleHeight + 8, textWidth, bodyHeight}, 13, 0xffffff, .82f * alpha);
        c.PopClip();
        DrawHistoryScroll(viewport, w, limit, historyDetailScroll, alpha);
    }

void IslandWindow::Impl::DrawHistoryScroll(const WidgetRect& viewport, float w, float limit, float scroll, float alpha) {
        if (limit <= 0 || viewport.height <= 0) return;
        const float thumb = std::max(12.f, viewport.height * viewport.height / (limit + viewport.height));
        const float offset = (viewport.height - thumb) * scroll / limit;
        canvas->Rounded({w - 16, viewport.y + offset, 2, thumb}, 1, 0xffffff, .3f * alpha);
    }

void IslandWindow::Impl::HistoryView(float w, float h, float alpha) {
        historyActions.clear();
        if (!history || alpha <= .01f || w < 120) return;
        if (const auto* detail = HistoryEntry(historyDetail)) {
            HistoryDetailView(*detail, w, h, alpha);
            return;
        }
        auto& c = *canvas;
        c.Text(view.english ? L"Reminder history" : L"提醒历史", {20, 34, w - 40, 24}, 15, 0xffffff,
               alpha, WidgetTextWeight::Semibold);
        if (history->empty()) {
            c.Text(view.english ? L"No reminders yet" : L"暂无提醒记录", {20, h / 2, w - 40, 22}, 13,
                   0xffffff, .5f * alpha, WidgetTextWeight::Normal, WidgetTextAlign::Center);
            return;
        }
        const WidgetRect viewport{14, HistoryTop, w - 28, std::max(0.f, h - HistoryTop - HistoryBottom)};
        if (!c.PushClip(viewport)) return;
        const float limit = HistoryScrollLimit();
        historyScroll = std::clamp(historyScroll, 0.f, limit);
        const auto addAction = [&](WidgetRect bounds, std::uint64_t id, bool remove) {
            const float bottom = std::min(bounds.y + bounds.height, viewport.y + viewport.height);
            bounds.y = std::max(bounds.y, viewport.y);
            if (bottom <= bounds.y) return;
            bounds.height = bottom - bounds.y;
            bounds.x += viewSlide;
            historyActions.push_back({bounds, id, remove});
        };
        const auto start = static_cast<std::size_t>(historyScroll / HistoryRowStep);
        for (std::size_t i = start; i < history->size(); ++i) {
            const float y = HistoryTop + static_cast<float>(i) * HistoryRowStep - historyScroll;
            if (y >= viewport.y + viewport.height) break;
            if (y + HistoryRowHeight <= viewport.y) continue;
            const auto& entry = (*history)[i];
            const WidgetRect row{14, y, viewport.width - (limit > 0 ? 8.f : 0.f), HistoryRowHeight};
            const bool removable = entry.id && deleteHistoryEntry;
            const float actionWidth = removable ? 34.f : 0.f;
            const auto hit = HistoryRowHit + static_cast<int>(historyActions.size());
            if (entry.id) {
                auto open = row;
                open.width -= actionWidth;
                addAction(open, entry.id, false);
            }
            const bool hot = entry.id && hoverHit == hit;
            c.Rounded(row, 9, entry.update ? 0x5472ed : 0xffffff,
                      (entry.update ? (hot ? .33f : .19f) : (hot ? .14f : .07f)) * alpha);
            DrawHistoryIcon(entry, row.x + 12, y + 19, alpha);
            const float right = row.x + row.width - 12 - actionWidth, left = row.x + 46;
            const float timeWidth = std::min(132.f, std::max(1.f, right - left) * .5f);
            const float sourceWidth = std::max(1.f, right - left - timeWidth - 6);
            const float textWidth = std::max(1.f, right - left - (entry.update ? 19.f : 0.f));
            c.Text(FitWeightedText(c, entry.source, sourceWidth, 10.5f, WidgetTextWeight::Normal),
                   {left, y + 5, sourceWidth, 14}, 10.5f, 0xffffff, .55f * alpha);
            c.Text(FitWeightedText(c, entry.time, timeWidth, 10.5f, WidgetTextWeight::Normal),
                   {right - timeWidth, y + 5, timeWidth, 14}, 10.5f, 0xffffff, .55f * alpha,
                   WidgetTextWeight::Normal, WidgetTextAlign::Right);
            c.Text(FitWeightedText(c, entry.title, textWidth, 13, WidgetTextWeight::Semibold),
                   {left, y + 19, textWidth, 19}, 13, 0xffffff, .96f * alpha, WidgetTextWeight::Semibold);
            c.Text(FitWeightedText(c, entry.body, textWidth, 11, WidgetTextWeight::Normal),
                   {left, y + 40, textWidth, 16}, 11, 0xffffff, .62f * alpha);
            if (entry.update) {
                c.Line(right - 6, y + 28, right - 2, y + 32, 0xffffff, .75f * alpha, 1.5f);
                c.Line(right - 2, y + 32, right - 6, y + 36, 0xffffff, .75f * alpha, 1.5f);
            }
            if (removable) {
                const WidgetRect remove{row.x + row.width - 31, y + 19, 28, 26};
                const auto removeHit = HistoryRowHit + static_cast<int>(historyActions.size());
                DrawToolDelete(remove, removeHit, alpha);
                addAction(remove, entry.id, true);
            }
        }
        c.PopClip();
        DrawHistoryScroll(viewport, w, limit, historyScroll, alpha);
    }

void IslandWindow::Impl::ReminderPage(float w, float, float alpha) {
        if (alpha <= .01f) return;
        auto& c = *canvas;
        c.AnnularSector(31, 66, 0, 9, 0, 360, 0xff9f0a, alpha);
        c.Rounded({27.5f, 62, 7, 6}, 2, 0xffffff, alpha);
        c.Rounded({26, 67, 10, 1.6f}, .8f, 0xffffff, alpha);
        c.Text(L"提醒", {48, 55, 120, 22}, 15, 0xffffff, alpha, WidgetTextWeight::Semibold);
        c.Text(L"清空", {w - 66, 58, 44, 18}, 12, 0xffffff, (hoverHit == 540 ? .9f : .5f) * alpha, WidgetTextWeight::Normal,
               WidgetTextAlign::Right);
        reminderRows.clear();
        const std::size_t rows = std::min<std::size_t>(reminders.size(), 3);
        for (std::size_t i = 0; i < rows; ++i) {
            const auto& entry = reminders[i];
            const auto live = todos.find ? todos.find(entry.id) : std::optional<IslandTodo>{};
            const float y = 83 + static_cast<float>(i) * 44;
            const WidgetRect row{14, y, w - 28, 41};
            reminderRows.push_back(row);
            const std::uint32_t tint = live && live->color ? live->color : 0xffffff;
            c.Rounded(row, 10, tint, (live && live->color ? (live->completed ? .16f : .28f) : .07f) * alpha);
            if (hoverHit == 520 + static_cast<int>(i) || hoverHit == 500 + static_cast<int>(i)) c.Rounded(row, 10, 0xffffff, .08f * alpha);
            const WidgetRect check{24, y + 11.5f, 18, 18};
            const bool done = live && live->completed;
            if (!live) c.AnnularSector(check.x + 9, check.y + 9, 7.6f, 9, 0, 360, 0xffffff, .25f * alpha);
            else if (done) {
                c.AnnularSector(check.x + 9, check.y + 9, 0, 9, 0, 360, Green, alpha);
                c.Line(check.x + 5, check.y + 9.5f, check.x + 8, check.y + 12.5f, 0xffffff, alpha, 1.8f);
                c.Line(check.x + 8, check.y + 12.5f, check.x + 13.5f, check.y + 6, 0xffffff, alpha, 1.8f);
            } else c.AnnularSector(check.x + 9, check.y + 9, 7.6f, 9, 0, 360, 0xffffff, .75f * alpha);
            const auto title = live ? live->title : entry.title;
            const float textWidth = w - 58 - 28;
            const auto fitted = FitWeightedText(c, title, textWidth, 13.5f, WidgetTextWeight::Semibold);
            c.Text(fitted, {52, y + 3, textWidth, 19}, 13.5f, 0xffffff, (done ? .5f : .95f) * alpha, WidgetTextWeight::Semibold);
            if (done) c.Line(52, y + 13, 52 + std::min(textWidth, c.MeasureText(fitted, 13.5f, WidgetTextWeight::Semibold)), y + 15,
                             0xffffff, .45f * alpha, 1);
            std::wstring detail = live ? (live->time.empty() ? entry.time : live->time) : L"已删除";
            if (live && !live->notes.empty()) detail += (detail.empty() ? L"" : L" · ") + live->notes;
            c.Text(FitWeightedText(c, detail, textWidth, 11.5f, WidgetTextWeight::Normal), {52, y + 22, textWidth, 16}, 11.5f, 0xffffff,
                   .55f * alpha);
        }
        if (reminders.size() > rows)
            c.Text(L"还有 " + std::to_wstring(reminders.size() - rows) + L" 条提醒", {22, 216, w - 44, 14}, 10.5f, 0xffffff,
                   .45f * alpha);
    }
}  // namespace lume::platform::windows
