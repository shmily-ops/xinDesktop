#include "platform/windows/clock/clock_card_styles.h"
#include "core/calendar/lunar_calendar.h"
#include <algorithm>
#include <cmath>

namespace lume::platform::windows {
namespace {
constexpr float Pi=3.14159265358979323846f;
constexpr auto Bold=WidgetTextWeight::Bold,Semi=WidgetTextWeight::Semibold;
constexpr auto Center=WidgetTextAlign::Center;
std::wstring Two(int n) { return (n<10?L"0":L"")+std::to_wstring(n); }
std::wstring Wide(std::string_view text) {
    if(text.empty())return {};
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(count<=0)return {};
    std::wstring result(static_cast<std::size_t>(count),0);
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),count);
    return result;
}
void Fit(WidgetCanvas& c,const std::wstring& text,WidgetRect r,float size,unsigned color,float alpha,WidgetTextWeight weight,
         WidgetTextAlign align=WidgetTextAlign::Left) {
    const float measured=c.MeasureText(text,size,weight);
    c.Text(text,r,size*std::min(1.f,r.width/std::max(1.f,measured)),color,alpha,weight,align);
}
void RadialLine(WidgetCanvas& c,float x,float y,float angle,float a,float b,unsigned color,float alpha,float thickness) {
    const float t=angle*Pi/180;
    c.Line(x+std::sin(t)*a,y-std::cos(t)*a,x+std::sin(t)*b,y-std::cos(t)*b,color,alpha,thickness);
}
void Analog(WidgetCanvas& c,const SYSTEMTIME& time,unsigned color,float alpha) {
    for(int i=0;i<60;++i)RadialLine(c,95,95,i*6.f,i%5?73.f:69.f,79,color,(i%5?.42f:.9f)*alpha,i%5?.7f:1.4f);
    for(int n:{12,3,6,9}) {
        const float a=n*Pi/6;
        c.Text(std::to_wstring(n),{95+std::sin(a)*55-13,95-std::cos(a)*55-12,26,24},19,color,alpha,Semi,Center);
    }
    const float minute=time.wMinute+time.wSecond/60.f,hour=(time.wHour%12)+minute/60;
    RadialLine(c,95,95,hour*30,-10,42,color,alpha,3.4f);
    RadialLine(c,95,95,minute*6,-13,61,color,alpha,2.2f);
    RadialLine(c,95,95,time.wSecond*6.f,-14,65,0xf7b8a0,alpha,1);
    c.Ellipse({92,92,6,6},color,alpha);
}
}
void DrawClockCardStyle(WidgetCanvas& c,clock::Style style,const clock::Appearance& p,const SYSTEMTIME& t,
                       float width,float height,const clock::Weather& weather) {
    const bool square=clock::IsCard(style);
    const float designWidth=square?190.f:400.f;
    const float k=std::min(width/designWidth,height/190.f);
    c.Offset((width-designWidth*k)/2,(height-190*k)/2);c.Scale(k);
    const auto color=static_cast<unsigned>(p.color),accent=static_cast<unsigned>(p.accent);
    const float alpha=p.alpha/255.f,aa=p.accentAlpha/255.f;
    const std::wstring hh=Two(p.twelveHour?(t.wHour%12?t.wHour%12:12):t.wHour),mm=Two(t.wMinute);
    const std::wstring time=hh+L":"+mm+L":"+Two(t.wSecond);
    const float day=(t.wHour*3600+t.wMinute*60+t.wSecond)/86400.f;
    if(style==clock::Style::Gradient) {
        constexpr const wchar_t* months[]{L"",L"JAN",L"FEB",L"MAR",L"APR",L"MAY",L"JUN",L"JUL",L"AUG",L"SEP",L"OCT",L"NOV",L"DEC"};
        constexpr const wchar_t* days[]{L"SUNDAY",L"MONDAY",L"TUESDAY",L"WEDNESDAY",L"THURSDAY",L"FRIDAY",L"SATURDAY"};
        const auto lunar=calendar::LookupLunar({t.wYear,t.wMonth,t.wDay});
        const auto date=std::wstring(months[std::clamp<int>(t.wMonth,1,12)])+L"."+Two(t.wDay)+L"."+std::to_wstring(t.wYear);
        c.Text(date,{29,22,109,18},10,color,alpha,Semi);
        Fit(c,Wide(lunar.lunarDate),{141,22,99,18},10,color,.85f*alpha,Semi,Center);
        const auto summary=weather.available?std::to_wstring(weather.temperature)+L"°C  "+weather.condition:
            weather.failed?L"天气暂不可用":L"设置天气位置";
        Fit(c,summary,{247,22,124,18},10,color,.85f*alpha,Semi,WidgetTextAlign::Right);
        c.GradientText(hh+L":"+mm,{21,40,358,106},100,color,alpha,.12f*alpha,Bold);
        Fit(c,days[t.wDayOfWeek%7],{23,128,354,40},32,color,alpha,Bold,Center);
    } else if(style==clock::Style::DayProgress) {
        c.AnnularSector(95,86,71,75,235,250,color,.13f*alpha);
        const int bands=std::max(1,static_cast<int>(std::ceil(day*50)));
        for(int i=0;i<bands;++i){
            const float part=static_cast<float>(i+1)/bands;
            const auto channel=[&](unsigned shift){
                return static_cast<unsigned>(176+((accent>>shift&255)-176.f)*part);
            };
            const unsigned tint=(channel(16)<<16)|(channel(8)<<8)|channel(0);
            c.AnnularSector(95,86,71,75,235+250*day*i/bands,250*day/bands+.1f,tint,aa);
        }
        for(int i=0;i<=48;++i) {
            const float a=235+250*i/48.f;
            RadialLine(c,95,86,a,i%8?65.f:62.f,68,color,(i%8?.28f:.76f)*alpha,i%8?.8f:1.4f);
            if(i%8==0) {
                const float angle=a*Pi/180;
                c.Text(std::to_wstring(i/2),{95+std::sin(angle)*53-10,86-std::cos(angle)*53-8,20,16},
                    9,color,.82f*alpha,Semi,Center);
            }
        }
        c.Ellipse({77,68,36,36},color,.08f*alpha);
        c.Rounded({88,76,14,2},1,color,alpha);
        c.Rounded({88,94,14,2},1,color,alpha);
        c.Polygon({89,79,101,79,95,85},color,.95f*alpha);
        c.Polygon({89,93,101,93,95,87},color,.95f*alpha);
        c.Line(95,84,95,89,color,alpha,1);
        c.Text(L"今日已过 "+std::to_wstring(static_cast<int>(day*100))+L"%",{15,121,160,22},13,color,alpha,Bold,Center);
        constexpr const wchar_t* labels[]{L"HOUR",L"MIN",L"SEC"};
        for(int i=0;i<3;++i)c.Text(labels[i],{18+54.f*i,144,47,11},7,color,.4f*alpha,Semi,Center);
        c.Text(time,{12,154,166,27},26,color,alpha,Bold,Center);
    } else if(style==clock::Style::Stacked) {
        if(p.material!=clock::kMaterialNone)c.Polygon({95,0,190,0,190,190,95,95},color,.065f*alpha);
        for(int i=0;i<60;++i) {
            const float a=i*Pi/30,s=std::sin(a),co=std::cos(a),r=82/std::max(std::abs(s),std::abs(co));
            const float inner=r-(i%5?4:7);
            c.Line(95+s*inner,95-co*inner,95+s*r,95-co*r,color,(i%5?.35f:.9f)*alpha,i%5?1:1.8f);
        }
        c.Text(hh,{29,25,132,75},70,color,alpha,Semi,Center);
        c.GradientText(mm,{29,96,132,73},70,color,.78f*alpha,.4f*alpha,Semi);
    } else if(style==clock::Style::Orbit) {
        c.AnnularSector(95,90,72,79,220,280,color,.13f*alpha);
        c.AnnularSector(95,90,72,79,220,280*day,accent,.72f*aa);
        for(int i=0;i<=56;++i)RadialLine(c,95,90,220+i*5.f,i%4?65.f:62.f,68,color,(i%4?.34f:.85f)*alpha,i%4?1:1.8f);
        c.AnnularSector(95,90,53,60,0,360,color,.045f*alpha);
        const float angle=(220+280*day)*Pi/180;
        const float sx=std::sin(angle),co=std::cos(angle);
        c.Line(95+sx*23,90-co*23,95+sx*55,90-co*55,color,alpha,10);
        c.Ellipse({95+sx*23-5,90-co*23-5,10,10},color,alpha);
        c.Ellipse({95+sx*55-5,90-co*55-5,10,10},color,alpha);
        c.Line(95+sx*25,90-co*25,95+sx*53,90-co*53,0x16181c,.85f*alpha,3);
        c.Ellipse({82,77,26,26},color,alpha);
        c.Text(L"今日\n已过",{83,79,24,20},7.5f,0x16181c,alpha,Bold,Center);
        c.OutlineRounded({49,155,92,23},11.5f,color,1.2f,.28f*alpha);
        c.Text(time,{49,155,92,23},16,color,alpha,Semi,Center);
    } else if(style==clock::Style::WeatherDial) {
        Analog(c,t,color,alpha);
        c.Line(190,27,190,163,color,.13f*alpha,.7f);
        const auto city=weather.available&&!weather.city.empty()?weather.city:L"天气";
        Fit(c,city,{215,25,155,17},10,color,.85f*alpha,Semi);
        c.Text(weather.available?std::to_wstring(weather.temperature)+L"°":L"--°",{211,42,161,64},
            53,color,alpha,Semi);
        Fit(c,weather.available?weather.condition:weather.failed?L"天气暂不可用":L"请先设置天气位置",
            {215,107,155,19},11,color,.88f*alpha,Semi);
        c.Text(weather.available&&weather.hasRange?
            L"↑ "+std::to_wstring(weather.high)+L"°   ↓ "+std::to_wstring(weather.low)+L"°":L"最高 --°   最低 --°",
            {215,129,160,17},10,color,.68f*alpha,WidgetTextWeight::Normal);
        constexpr const wchar_t* days[]{L"Sun",L"Mon",L"Tue",L"Wed",L"Thu",L"Fri",L"Sat"};
        constexpr const wchar_t* months[]{L"",L"Jan",L"Feb",L"Mar",L"Apr",L"May",L"Jun",L"Jul",L"Aug",L"Sep",L"Oct",L"Nov",L"Dec"};
        c.Text(std::wstring(days[t.wDayOfWeek%7])+L" "+months[std::clamp<int>(t.wMonth,1,12)]+L" "+std::to_wstring(t.wDay),
            {215,155,155,20},12,color,alpha,Semi);
    }
    c.Scale(1);c.Offset(0,0);
}
}
