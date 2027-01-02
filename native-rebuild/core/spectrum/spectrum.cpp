#include "core/spectrum/spectrum.h"
#include "vendor/nlohmann/json.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <utility>
namespace lume::spectrum {
namespace {
bool ValidBar(const BarStyle& b){
    return b.barWidth>=MinBarWidth&&b.barWidth<=MaxBarWidth&&b.barGap>=MinBarGap&&b.barGap<=MaxBarGap&&
        b.color>=0&&b.color<=0xffffff&&b.alpha>=0&&b.alpha<=255;
}
// `colored`: the object carries "color" and "alpha" (样式二). A file from
// before 组件颜色 has only width and gap, and reads as white.
bool ReadBar(const nlohmann::json& value,BarStyle& out,bool colored){
    const bool hasColor=colored&&value.is_object()&&value.size()==4;
    if(!value.is_object()||(value.size()!=2&&!hasColor)||!value.contains("barWidth")||!value["barWidth"].is_number_integer()||
       !value.contains("barGap")||!value["barGap"].is_number_integer())return false;
    out.barWidth=value["barWidth"].get<int>();out.barGap=value["barGap"].get<int>();
    if(hasColor){
        if(!value.contains("color")||!value["color"].is_number_integer()||!value.contains("alpha")||!value["alpha"].is_number_integer())return false;
        out.color=value["color"].get<int>();out.alpha=value["alpha"].get<int>();
    }
    // 样式二 used to be square blocks at 9/1. That untouched default becomes
    // the new thin-bar default 4/1; a width the user chose is kept.
    else if(colored&&out.barWidth==9&&out.barGap==1)out.barWidth=4;
    return ValidBar(out);
}
std::string WriteBar(const BarStyle& b,bool colored){
    return "{\"barWidth\":"+std::to_string(b.barWidth)+",\"barGap\":"+std::to_string(b.barGap)+
        (colored?",\"color\":"+std::to_string(b.color)+",\"alpha\":"+std::to_string(b.alpha):std::string())+"}";
}
}
const char* StyleName(Style style){return style==Style::Pulse?"pulse":style==Style::Blocks?"blocks":style==Style::Waves?"waves":"ribbon";}
int ScalePercent(const widget::Preferences& window){
    return std::clamp(widget::ScalePercent(window,WindowLimits.defaultWidth,WindowLimits.defaultHeight),MinScale,MaxScale);
}
widget::Preferences Scaled(widget::Preferences window,int percent){
    percent=std::clamp(percent,MinScale,MaxScale);
    return widget::Scaled(std::move(window),percent,WindowLimits.defaultWidth,WindowLimits.defaultHeight,WindowLimits);
}
bool DecodePreferences(const std::string& text,Preferences& out){
    if(text.empty()||text.size()>8192)return false;
    try{
        using Json=nlohmann::json;
        std::array<std::set<std::string>,4> keys;
        const auto value=Json::parse(text,[&](int depth,Json::parse_event_t event,Json& parsed){
            if(depth<0||depth>=static_cast<int>(keys.size()))throw std::runtime_error("settings depth");
            if(event==Json::parse_event_t::object_start)keys[static_cast<std::size_t>(depth)].clear();
            if(event==Json::parse_event_t::key&&!keys[static_cast<std::size_t>(depth-1)].insert(parsed.get<std::string>()).second)
                throw std::runtime_error("duplicate key");
            return true;
        });
        Preferences p;
        // A file from before 样式一 existed has only "blocks": that was the only look, not a
        // choice, so it opens on the new default 样式一 and keeps its blocks settings.
        // "waves" (样式三) came later still and is optional; a file without it
        // reads the default.
        const bool hasMaterial=value.is_object()&&value.contains("version");
        if(!value.is_object()||value.size()<3||value.size()>6||
            (hasMaterial&&(!value["version"].is_number_integer()||value["version"]!=2))||!value.contains("window")||
            !value.contains("style")||!value["style"].is_string()||!value.contains("blocks")||
            value.size()!=3u+hasMaterial+value.contains("pulse")+value.contains("waves")||
            (value.contains("waves")&&!value.contains("pulse")))return false;
        const auto style=value["style"].get<std::string>();
        if(style=="pulse")p.style=Style::Pulse;else if(style=="blocks")p.style=Style::Blocks;
        else if(style=="waves"&&value.contains("waves"))p.style=Style::Waves;
        // 样式四 shares the same saved shape as 样式三 (no extra key needed).
        else if(style=="ribbon"&&value.contains("waves"))p.style=Style::Ribbon;else return false;
        if(!value.contains("pulse"))p.style=Style::Pulse;
        if(!ReadBar(value["blocks"],p.blocks,true)||(value.contains("pulse")&&!ReadBar(value["pulse"],p.pulse,false))||
           (value.contains("waves")&&!ReadBar(value["waves"],p.waves,false)))return false;
        if(!widget::Decode(value["window"].dump(),p.window,WindowLimits))return false;
        // Older spectrum windows were always bare, regardless of the shared
        // geometry record's material string. Preserve that appearance.
        if(!hasMaterial){
            p.window.transparent=true;p.window.frosted=p.window.acrylic=p.window.solid=false;
        }else if(p.window.solid||p.window.acrylic)return false;
        out=std::move(p);return true;
    }catch(...){return false;}
}
bool EncodePreferences(const Preferences& p,std::string& out){
    std::string window;
    if(p.window.solid||p.window.acrylic||!ValidBar(p.pulse)||!ValidBar(p.blocks)||!ValidBar(p.waves)||
        !widget::Encode(p.window,window,WindowLimits))return false;
    out=std::string("{\"version\":2,\"style\":\"")+StyleName(p.style)+"\",\"pulse\":"+WriteBar(p.pulse,false)+
        ",\"blocks\":"+WriteBar(p.blocks,true)+",\"waves\":"+WriteBar(p.waves,false)+",\"window\":"+window+"}";
    return true;
}
LoadedPreferences PreferencesStore::Load(const std::string& path)const{
    LoadedPreferences loaded;
    if(path.empty()){loaded.state=widget::LoadState::Failed;return loaded;}
    std::string text;
    if(files_.Exists(path)){
        if(files_.ReadBounded(path,8192,text)&&DecodePreferences(text,loaded.value)){loaded.state=widget::LoadState::Loaded;return loaded;}
        loaded.state=widget::LoadState::Failed;
    }
    if(files_.Exists(path+".bak"))
        loaded.state=files_.ReadBounded(path+".bak",8192,text)&&DecodePreferences(text,loaded.value)?
            widget::LoadState::Recovered:widget::LoadState::Failed;
    return loaded;
}
bool PreferencesStore::Save(const std::string& path,const Preferences& p){
    std::string text;if(path.empty()||!EncodePreferences(p,text))return false;
    std::string original;bool validOriginal=false;
    if(files_.Exists(path)){
        Preferences previous;
        if(!files_.ReadBounded(path,8192,original))return false;
        validOriginal=DecodePreferences(original,previous);
        if(!validOriginal){
            bool isolated=false;
            for(unsigned i=0;i<1024;++i){
                const auto destination=path+".corrupt"+(i?"."+std::to_string(i):"");
                if(!files_.Exists(destination)){isolated=files_.Rename(path,destination);break;}
            }
            if(!isolated)return false;
        }
    }
    const auto temporary=path+".tmp",backup=path+".bak.tmp";
    const auto fail=[&]{files_.Remove(temporary);files_.Remove(backup);return false;};
    if(!files_.Write(temporary,text))return fail();
    if(validOriginal&&(!files_.Write(backup,original)||!files_.Rename(backup,path+".bak")))return fail();
    if(!files_.Rename(temporary,path))return fail();
    return true;
}

std::size_t BarCount(float width,int barWidth,int barGap){
    const float pitch=static_cast<float>(std::max(1,barWidth+barGap));
    const float usable=width-16+static_cast<float>(barGap);  // 8 DIP padding each side
    return usable<pitch?0:std::min<std::size_t>(512,static_cast<std::size_t>(usable/pitch));
}

namespace {
template<std::size_t N>
struct FftPlan {
    std::array<float,N> window{};
    std::array<std::size_t,N> reversed{};
    std::array<std::complex<float>,N> twiddles{};
    FftPlan(){
        constexpr float pi=3.14159265358979f;
        for(std::size_t i=0;i<N;++i)window[i]=.5f-.5f*std::cos(2*pi*static_cast<float>(i)/static_cast<float>(N-1));
        for(std::size_t i=1,j=0;i<N;++i){std::size_t bit=N>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;reversed[i]=j;}
        for(std::size_t length=2;length<=N;length<<=1){
            const float angle=-2*pi/static_cast<float>(length);
            const std::complex<float> step(std::cos(angle),std::sin(angle));
            std::complex<float> w(1,0);
            for(std::size_t k=0;k<length/2;++k){twiddles[length/2+k]=w;w*=step;}
        }
    }
};
template<std::size_t N>
void ComputeMagnitudes(const float* frame,std::size_t count,std::vector<float>& out){
    static const FftPlan<N> plan;
    thread_local std::array<std::complex<float>,N> data;
    const auto used=std::min(N,count);
    for(std::size_t i=0;i<used;++i)data[i]={frame[i]*plan.window[i],0};
    std::fill(data.begin()+used,data.end(),std::complex<float>{});
    // Iterative radix-2 FFT.
    for(std::size_t i=1;i<N;++i)if(i<plan.reversed[i])std::swap(data[i],data[plan.reversed[i]]);
    for(std::size_t length=2;length<=N;length<<=1){
        for(std::size_t i=0;i<N;i+=length){
            for(std::size_t k=0;k<length/2;++k){
                const auto u=data[i+k],v=data[i+k+length/2]*plan.twiddles[length/2+k];
                data[i+k]=u+v;data[i+k+length/2]=u-v;
            }
        }
    }
    out.resize(N/2);
    // Normalise so a full-scale sine reads about 1.
    for(std::size_t i=0;i<out.size();++i)out[i]=std::abs(data[i])*4/static_cast<float>(N);
}
}
void Magnitudes(const float* frame,std::size_t count,std::vector<float>& out){
    if(count==FineFrameSize)ComputeMagnitudes<FineFrameSize>(frame,count,out);
    else if(count==MediumFrameSize)ComputeMagnitudes<MediumFrameSize>(frame,count,out);
    else {
        // Other lengths preserve the original fixed-window behaviour.
        std::array<float,FineFrameSize> padded{};
        if(frame)std::copy_n(frame,std::min(count,FineFrameSize),padded.begin());
        ComputeMagnitudes<FineFrameSize>(padded.data(),std::min(count,FineFrameSize),out);
    }
}
void Magnitudes(const std::vector<float>& frame,std::vector<float>& out){
    Magnitudes(frame.data(),frame.size(),out);
}
std::vector<float> Magnitudes(const std::vector<float>& frame){std::vector<float> out;Magnitudes(frame,out);return out;}

namespace {
constexpr float LowCut=50,HighCut=10000;
// Weight of a band at f kHz: f above 1 kHz (cava's equaliser), f^0.6 below.
// Tuned on a recording of the reference playing the same audio, where its
// bass bars sit lower than the mids beside them; the level stays linear.
constexpr float BassTilt=.6f;
// First bin of each band plus one past the last band (count+1 entries).
struct BandPlan {std::size_t count=0,bins=0;unsigned sampleRate=0;std::vector<std::size_t> edges;std::vector<float> weights;};
const BandPlan& PlanBands(std::size_t count,unsigned sampleRate,std::size_t bins){
    // Two bounded entries cover both halves of an odd stereo bar count; two
    // more retain the alternate resolution after a demand-tier switch.
    thread_local std::array<BandPlan,4> cache;
    thread_local unsigned slot=0;
    for(const auto& plan:cache)if(!plan.edges.empty()&&plan.count==count&&plan.sampleRate==sampleRate&&plan.bins==bins)return plan;
    auto& plan=cache[slot++%cache.size()];plan.count=count;plan.sampleRate=sampleRate;plan.bins=bins;
    auto& edges=plan.edges;edges.assign(count+1,0);plan.weights.assign(count,0);
    if(!count||!bins||!sampleRate)return plan;
    const float high=std::min(HighCut,static_cast<float>(sampleRate)*.5f);
    // The FFT length is twice the number of real magnitude bins; infer it
    // from the supplied magnitude array so medium frames keep exact Hz/bin.
    const float binHz=static_cast<float>(sampleRate)/static_cast<float>(bins*2);
    for(std::size_t n=0;n<=count;++n){
        const float hz=LowCut*std::pow(high/LowCut,static_cast<float>(n)/static_cast<float>(count));
        auto bin=static_cast<std::size_t>(hz/binHz);
        if(n&&bin<=edges[n-1])bin=edges[n-1]+1;
        edges[n]=std::min(bin,bins);
    }
    for(std::size_t n=0;n<count;++n){
        const float khz=static_cast<float>(std::min(edges[n],bins-1))*binHz/1000;
        plan.weights[n]=khz>=1?khz:std::pow(khz,BassTilt);
    }
    return plan;
}
}
std::pair<std::size_t,std::size_t> BandBins(std::size_t index,std::size_t count,unsigned sampleRate,std::size_t bins){
    const auto& edges=PlanBands(count,sampleRate,bins).edges;
    if(index>=count||!bins)return {0,0};
    const auto first=std::min(edges[index],bins-1);
    return {first,std::clamp(edges[index+1]?edges[index+1]-1:0,first,bins-1)};
}

std::vector<float> Bands(const std::vector<float>& magnitudes,unsigned sampleRate,std::size_t count){
    std::vector<float> out(count,0.f);
    if(!count||magnitudes.empty()||!sampleRate)return out;
    const auto& plan=PlanBands(count,sampleRate,magnitudes.size());const auto& edges=plan.edges;
    for(std::size_t b=0;b<count;++b){
        const auto first=std::min(edges[b],magnitudes.size()-1);
        const auto last=std::clamp(edges[b+1]?edges[b+1]-1:0,first,magnitudes.size()-1);
        float sum=0;
        for(std::size_t i=first;i<=last;++i)sum+=magnitudes[i];
        // Music is quieter the higher it goes; weighting by frequency evens
        // the bars out across the width (1 kHz reads as is).
        out[b]=sum/static_cast<float>(last-first+1)*plan.weights[b];
    }
    return out;
}

std::vector<float> StereoBands(const std::vector<float>& left,const std::vector<float>& right,
                               unsigned sampleRate,std::size_t count){
    const std::size_t half=count/2;
    auto out=Bands(left,sampleRate,half);
    std::reverse(out.begin(),out.end());
    const auto second=Bands(right,sampleRate,count-half);
    out.insert(out.end(),second.begin(),second.end());
    return out;
}

void Motion::Step(std::vector<float>& shown,const std::vector<float>& bands,float seconds){
    const auto n=bands.size();
    if(peak_.size()!=n){
        peak_.assign(n,0.f);fall_.assign(n,0.f);memory_.assign(n,0.f);previous_.assign(n,0.f);
        reference_=0;lowSeconds_=0;silenceSeconds_=0;
    }
    shown.resize(n);
    if(seconds<=0)return;
    // cava's constants are per frame at 60 frames a second.
    constexpr float NoiseReduction=.77f,FallStep=.028f,Headroom=1.1f;
    // A paused loopback endpoint still delivers dither and low-level noise.
    // Gate it before it can prime the recent-peak reference. Audible music is
    // normalised against a short-window peak rather than a long-lived gain:
    // the reference follows a new peak immediately, releases slowly, and
    // catches up quickly when a sustained passage stays far below it. That
    // keeps quiet intros and quiet passages visible without amplifying the
    // pause floor or taking tens of seconds to recover after a loud section.
    constexpr float NoiseFloor=.0006f;
    constexpr float ReleaseTau=4.f;
    constexpr float LowTrigger=.35f,LowHold=.25f,LowTau=.15f,RecoveryDone=.9f;
    constexpr float SilenceHangover=.35f,ShapeExponent=.7f;
    const float frames=std::clamp(seconds*60,.25f,4.f);
    const float gravity=std::max(1.f,1.54f/NoiseReduction),keep=std::pow(NoiseReduction,frames);
    float peak=0.f;
    for(const float band:bands)if(std::isfinite(band))peak=std::max(peak,band);
    const bool audible=peak>NoiseFloor;
    float inverseReference=0.f;
    if(audible){
        silenceSeconds_=0;
        if(peak>reference_){
            reference_=peak;lowSeconds_=0;
        }else{
            const float level=peak/reference_;
            if(lowSeconds_>=LowHold){
                if(level<RecoveryDone){
                    reference_=peak+(reference_-peak)*std::exp(-seconds/LowTau);
                }else{
                    lowSeconds_=0;
                    reference_=peak+(reference_-peak)*std::exp(-seconds/ReleaseTau);
                }
            }else{
                if(level<LowTrigger)lowSeconds_+=seconds;
                else lowSeconds_=0;
                const float tau=lowSeconds_>=LowHold?LowTau:ReleaseTau;
                reference_=peak+(reference_-peak)*std::exp(-seconds/tau);
            }
        }
        inverseReference=reference_>0?1.f/reference_:0.f;
    }else{
        silenceSeconds_+=seconds;
        if(silenceSeconds_>=SilenceHangover){reference_=0;lowSeconds_=0;}
    }
    for(std::size_t i=0;i<n;++i){
        const float input=audible&&std::isfinite(bands[i])?bands[i]:0.f;
        float value=std::clamp(input*inverseReference,0.f,1.f);
        // Mild soft compression keeps quiet bars visible after normalising to
        // the recent peak; scale to the integral filter's DC input so its
        // steady-state peak still lands at 1.
        value=std::pow(value,ShapeExponent)*(1-NoiseReduction);
        if(value<previous_[i]){
            value=std::max(0.f,peak_[i]*(1-fall_[i]*fall_[i]*gravity));
            fall_[i]+=FallStep*frames;
        }else{peak_[i]=value;fall_[i]=0;}
        previous_[i]=value;
        value=memory_[i]*keep+value*(1-keep)/(1-NoiseReduction);
        memory_[i]=value;
        // Drawn at 1.1, the tallest bar just touches the top.
        shown[i]=std::clamp(value*Headroom,0.f,1.f);
    }
}
}
