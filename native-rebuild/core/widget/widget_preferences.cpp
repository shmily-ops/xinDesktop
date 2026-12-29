#include "core/widget/widget_preferences.h"
#include "core/settings/fixed_json_reader.h"
#include <algorithm>
#include <cmath>
namespace lume::widget {
Preferences Defaults(Limits limits){
    Preferences p;p.width=limits.defaultWidth;p.height=limits.defaultHeight;p.frosted=limits.defaultFrosted;return p;
}
bool Valid(const Preferences& p,Limits l){
    return p.width>=l.minWidth&&p.width<=l.maxWidth&&p.height>=l.minHeight&&p.height<=l.maxHeight&&
        p.x>=-100000&&p.x<=100000&&p.y>=-100000&&p.y<=100000&&p.panelColor>=0&&p.panelColor<=0xffffff&&
        p.textColor>=0&&p.textColor<=0xffffff&&p.style>=1&&p.style<=l.maxStyle;
}
Preferences Clamped(Preferences p,Limits l){
    p.width=p.width<l.minWidth?l.minWidth:p.width>l.maxWidth?l.maxWidth:p.width;
    p.height=p.height<l.minHeight?l.minHeight:p.height>l.maxHeight?l.maxHeight:p.height;
    p.x=p.x<-100000?-100000:p.x>100000?100000:p.x;
    p.y=p.y<-100000?-100000:p.y>100000?100000:p.y;
    return p;
}
int ScalePercent(const Preferences& value,int defaultWidth){
    if(defaultWidth<=0)return 100;
    return std::clamp((value.width*100+defaultWidth/2)/defaultWidth,MinScalePercent,MaxScalePercent);
}
int ScalePercent(const Preferences& value,int defaultWidth,int defaultHeight){
    if(defaultWidth<=0||defaultHeight<=0)return 100;
    if(value.width==defaultWidth&&value.height==defaultHeight)return 100;
    const double widthScale=static_cast<double>(value.width)/defaultWidth;
    const double heightScale=static_cast<double>(value.height)/defaultHeight;
    const double scale=std::abs(widthScale-1)>=std::abs(heightScale-1)?widthScale:heightScale;
    int measured=std::clamp(static_cast<int>(std::lround(scale*100)),MinScalePercent,MaxScalePercent);
    // Reserve 100% for the exact baseline pair, including when custom width
    // and height changes happen to average back to 100%.
    if(measured==100)measured=scale>=1?101:99;
    return measured;
}
Preferences Scaled(Preferences value,int percent,int defaultWidth,Limits limits){
    percent=std::clamp(percent,MinScalePercent,MaxScalePercent);
    if(defaultWidth<=0)defaultWidth=limits.defaultWidth;
    const double aspect=value.width>0?static_cast<double>(value.height)/value.width:
        static_cast<double>(limits.defaultHeight)/std::max(1,defaultWidth);
    const int requestedWidth=(defaultWidth*percent+50)/100;
    value.width=std::clamp(requestedWidth,limits.minWidth,limits.maxWidth);
    value.height=std::clamp(static_cast<int>(std::lround(value.width*aspect)),limits.minHeight,limits.maxHeight);
    return value;
}
Preferences Scaled(Preferences value,int percent,int defaultWidth,int defaultHeight,Limits limits){
    percent=std::clamp(percent,MinScalePercent,MaxScalePercent);
    if(defaultWidth<=0)defaultWidth=limits.defaultWidth;
    if(defaultHeight<=0)defaultHeight=limits.defaultHeight;
    const double requested=percent/100.0;
    const double minimum=std::max(static_cast<double>(limits.minWidth)/defaultWidth,
                                  static_cast<double>(limits.minHeight)/defaultHeight);
    const double maximum=std::min(static_cast<double>(limits.maxWidth)/defaultWidth,
                                  static_cast<double>(limits.maxHeight)/defaultHeight);
    const double scale=std::clamp(requested,minimum,maximum);
    value.width=std::clamp(static_cast<int>(std::lround(defaultWidth*scale)),limits.minWidth,limits.maxWidth);
    value.height=std::clamp(static_cast<int>(std::lround(defaultHeight*scale)),limits.minHeight,limits.maxHeight);
    return value;
}
bool Decode(const std::string& input,Preferences& out,Limits limits,bool* migratedSize){
    if(input.size()>8192)return false;
    settings::Reader reader(input);auto p=Defaults(limits);unsigned seen=0;int version=0;
    if(!reader.Take('{'))return false;
    do{
        std::string key;if(!reader.String(key)||!reader.Take(':'))return false;unsigned bit=0;
        if(key=="version"){bit=1;if(!reader.Integer(version)||(version!=1&&version!=2))return false;}
        else if(key=="enabled"){bit=2;if(!reader.Boolean(p.enabled))return false;}
        else if(key=="locked"){bit=4;if(!reader.Boolean(p.locked))return false;}
        // "liquid-glass-studio" is an earlier name for "liquid-glass".
        else if(key=="material"){bit=8;std::string value;if(!reader.String(value)||(value!="liquid-glass"&&value!="liquid-glass-studio"&&value!="frosted-glass"&&value!="acrylic"&&value!="solid"&&value!="none"))return false;p.solid=value=="solid";p.transparent=value=="none";p.frosted=value=="frosted-glass";p.acrylic=value=="acrylic";}
        else if(key=="placed"){bit=16;if(!reader.Boolean(p.placed))return false;}
        else if(key=="x"){bit=32;if(!reader.Integer(p.x))return false;}
        else if(key=="y"){bit=64;if(!reader.Integer(p.y))return false;}
        else if(key=="width"){bit=128;if(!reader.Integer(p.width))return false;}
        else if(key=="height"){bit=256;if(!reader.Integer(p.height))return false;}
        else if(key=="panelColor"){bit=512;if(!reader.Integer(p.panelColor)||p.panelColor<0||p.panelColor>0xffffff)return false;}  // Optional.
        else if(key=="textColor"){bit=1024;if(!reader.Integer(p.textColor)||p.textColor<0||p.textColor>0xffffff)return false;}
        else if(key=="style"){bit=2048;if(!reader.Integer(p.style)||p.style<1||p.style>limits.maxStyle)return false;}
        else return false;
        if(seen&bit)return false;
        seen|=bit;
    }while(reader.Take(','));
    if(!reader.Take('}')||!reader.End()||(seen&511)!=511||!Valid(p,limits))return false;
#ifdef LUME_NATIVE_WIDGETS_NO_ACRYLIC
    p.acrylic=false; // The legacy name was valid; use liquid glass in the native settings shell.
#endif
    const bool migrate=limits.percentSize&&version==1;
    if(migrate){p.width=limits.defaultWidth;p.height=limits.defaultHeight;}
    if(migratedSize)*migratedSize=migrate;
    out=p;return true;
}
bool Encode(const Preferences& p,std::string& out,Limits limits){
    if(!Valid(p,limits))return false;
    out=std::string("{\"version\":")+(limits.percentSize?"2":"1")+",\"enabled\":"+(p.enabled?"true":"false")+
        ",\"locked\":"+(p.locked?"true":"false")+",\"material\":\""+(p.transparent?"none":p.solid?"solid":p.acrylic?"acrylic":p.frosted?"frosted-glass":"liquid-glass")+
        "\",\"placed\":"+(p.placed?"true":"false")+",\"x\":"+std::to_string(p.x)+",\"y\":"+std::to_string(p.y)+
        ",\"width\":"+std::to_string(p.width)+",\"height\":"+std::to_string(p.height)+
        (p.panelColor!=0x2c2c2e?",\"panelColor\":"+std::to_string(p.panelColor):std::string{})+
        (p.textColor!=0xffffff?",\"textColor\":"+std::to_string(p.textColor):std::string{})+
        (p.style!=1?",\"style\":"+std::to_string(p.style):std::string{})+"}";
    return true;
}
}
