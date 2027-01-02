#include "platform/windows/spectrum/spectrum_capture.h"
#include "core/spectrum/spectrum.h"
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
namespace lume::platform::windows {
using Microsoft::WRL::ComPtr;
namespace {
constexpr auto Interval=std::chrono::milliseconds(16);  // about 60 frames a second
// Without packets for this long the output is silent: let the bars fall.
constexpr auto SilenceAfter=std::chrono::milliseconds(150);
// After this much silence stop waking the UI until sound returns.
constexpr auto IdleAfter=std::chrono::seconds(1);
// Loopback dither while paused is far below audible content; do not treat it
// as playback activity that keeps the capture worker and UI awake.
constexpr float AudibleSamplePeak=.0001f;
// Notifications normally route immediately; a cheap ID check also covers a
// failed notification registration or a missed driver notification.
constexpr auto RouteCheckInterval=std::chrono::seconds(1);

struct RouteSignal { std::atomic<std::uint64_t> revision{0}; };
class EndpointNotifications final:public IMMNotificationClient {
public:
    explicit EndpointNotifications(std::shared_ptr<RouteSignal> signal):signal_(std::move(signal)){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** value) override {
        if(!value)return E_POINTER;
        *value=nullptr;
        if(iid!=__uuidof(IUnknown)&&iid!=__uuidof(IMMNotificationClient))return E_NOINTERFACE;
        *value=static_cast<IMMNotificationClient*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++references_;}
    ULONG STDMETHODCALLTYPE Release() override {const auto count=--references_;if(!count)delete this;return count;}
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow,ERole role,LPCWSTR) override {
        if(flow==eRender&&role==eConsole)signal_->revision.fetch_add(1,std::memory_order_relaxed);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {Changed();return S_OK;}
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {Changed();return S_OK;}
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR,DWORD) override {Changed();return S_OK;}
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,const PROPERTYKEY) override {return S_OK;}
private:
    // No device calls, UI ownership, locks or teardown on an audio callback.
    void Changed(){signal_->revision.fetch_add(1,std::memory_order_relaxed);}
    std::atomic<ULONG> references_{1};
    std::shared_ptr<RouteSignal> signal_;
};
struct EndpointRoute {
    std::shared_ptr<RouteSignal> signal=std::make_shared<RouteSignal>();
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<EndpointNotifications> notifications;
    bool registered=false;
    bool Default(ComPtr<IMMDevice>& device,std::wstring& id){
        if(!devices){
            if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&devices))))return false;
            notifications.Attach(new EndpointNotifications(signal));
            // MMDevice does not retain this callback; keep our reference until
            // it is unregistered, and release all COM objects on this worker.
            registered=SUCCEEDED(devices->RegisterEndpointNotificationCallback(notifications.Get()));
        }
        if(FAILED(devices->GetDefaultAudioEndpoint(eRender,eConsole,&device)))return false;
        LPWSTR rawId=nullptr;
        const HRESULT result=device->GetId(&rawId);
        if(SUCCEEDED(result)&&rawId)id=rawId;
        CoTaskMemFree(rawId);
        return SUCCEEDED(result)&&!id.empty();
    }
    void Close(){
        if(registered)devices->UnregisterEndpointNotificationCallback(notifications.Get());
        registered=false;notifications.Reset();devices.Reset();
    }
    ~EndpointRoute(){Close();}
};

struct Stream {
    ComPtr<IAudioClient> client;ComPtr<IAudioCaptureClient> capture;
    unsigned rate=0,channels=0;bool floating=false;unsigned bits=0;
    bool Open(IMMDevice* device){
        if(!device||FAILED(device->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(client.GetAddressOf()))))
            return false;
        WAVEFORMATEX* format=nullptr;
        if(FAILED(client->GetMixFormat(&format))||!format)return false;
        rate=format->nSamplesPerSec;channels=format->nChannels;bits=format->wBitsPerSample;
        floating=format->wFormatTag==WAVE_FORMAT_IEEE_FLOAT||
            (format->wFormatTag==WAVE_FORMAT_EXTENSIBLE&&
             reinterpret_cast<WAVEFORMATEXTENSIBLE*>(format)->SubFormat==KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        const bool supported=channels>0&&rate>0&&((floating&&bits==32)||(!floating&&bits==16));
        const HRESULT hr=supported?client->Initialize(AUDCLNT_SHAREMODE_SHARED,AUDCLNT_STREAMFLAGS_LOOPBACK,
            1000000,0,format,nullptr):E_FAIL;
        CoTaskMemFree(format);
        return SUCCEEDED(hr)&&SUCCEEDED(client->GetService(IID_PPV_ARGS(&capture)))&&SUCCEEDED(client->Start());
    }
    void Close(){if(client)client->Stop();capture.Reset();client.Reset();rate=channels=bits=0;floating=false;}
};

// Lightweight five-band meter, used when the widget draws only a few bars.
// It follows the reference's biquad design: per-band recent-peak normalisation
// and squared channel difference so quiet music still moves without noise.
class CoarseMeter {
public:
    void Configure(unsigned sampleRate){
        const float rate=static_cast<float>(sampleRate?sampleRate:48000);
        if(rate==rate_&&!bands_.empty())return;
        rate_=rate;chunk_=std::max(1u,static_cast<unsigned>(rate*.012f));
        static constexpr float frequencies[5]={70.f,230.f,750.f,2400.f,7000.f};
        for(std::size_t i=0;i<bands_.size();++i){
            const float w=6.28318530718f*std::min(frequencies[i]/rate,.45f);
            const float k=std::sin(w)/(2.f*.9f),a0=1.f+k;
            bands_[i]={k/a0,-2.f*std::cos(w)/a0,(1.f-k)/a0,0,0,0,0};
        }
        Reset();
    }
    void Reset(){
        for(auto& b:bands_)b.x1=b.x2=b.y1=b.y2=0;
        top_.fill(0);sum_.fill(0);n_=0;levels_.fill(0);have_=false;
    }
    void Push(float x){
        if(!rate_)Configure(48000);
        for(std::size_t i=0;i<bands_.size();++i){
            auto& b=bands_[i];
            const float y=b.b*(x-b.x2)-b.a1*b.y1-b.a2*b.y2;
            b.x2=b.x1;b.x1=x;b.y2=b.y1;b.y1=y;
            sum_[i]+=y*y;
        }
        if(++n_<chunk_)return;
        for(std::size_t i=0;i<levels_.size();++i){
            const float tap=std::sqrt(sum_[i]/static_cast<float>(n_));
            top_[i]=std::max(std::max(top_[i]*.998f,tap),.0006f);
            const float v=std::clamp(tap/top_[i],0.f,1.f);
            levels_[i]=v*v*(3.f-2.f*v);
            sum_[i]=0;
        }
        n_=0;have_=true;
    }
    std::array<float,5> Levels()const{return have_?levels_:std::array<float,5>{};}
private:
    struct Band { float b=0,a1=0,a2=0,x1=0,x2=0,y1=0,y2=0; };
    std::array<Band,5> bands_{};
    std::array<float,5> top_{},sum_{},levels_{};
    float rate_=0;
    unsigned chunk_=1,n_=0;
    bool have_=false;
};
// Map the five coarse bands onto the same mirrored stereo layout as cava:
// bass at the centre, treble at the edges.
std::vector<float> ExpandCoarse(const std::array<float,5>& bands,std::size_t count){
    std::vector<float> out(count,0.f);
    if(!count)return out;
    const auto value=[&](float position){
        const float x=std::clamp(position,0.f,1.f)*4.f;
        const std::size_t i=std::min<std::size_t>(3,static_cast<std::size_t>(x));
        const float blend=x-static_cast<float>(i);
        return bands[i]*(1.f-blend)+bands[i+1]*blend;
    };
    const std::size_t half=count/2,rest=count-half;
    for(std::size_t i=0;i<half;++i)
        out[i]=value(half<=1?0.f:static_cast<float>(half-1-i)/static_cast<float>(half-1));
    for(std::size_t i=0;i<rest;++i)
        out[half+i]=value(rest<=1?0.f:static_cast<float>(i)/static_cast<float>(rest-1));
    return out;
}
}
struct SpectrumCapture::State {
    explicit State(std::function<void()> notify):notify(std::move(notify)){}
    ~State(){Stop();}
    bool Start(){
        if(worker.joinable())return true;
        stop=false;idle=false;
        worker=std::thread([this]{Run();});
        return true;
    }
    void Stop(){
        {std::lock_guard lock(mutex);stop=true;}
        wake.notify_all();
        if(worker.joinable())worker.join();
        std::lock_guard lock(mutex);latest={};
    }
    void Run(){
        const bool com=SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
        // Left and right are kept apart: the bars show them mirrored, as in
        // the reference (cava's stereo layout). Mono plays on both sides;
        // more channels contribute their front left and right.
        std::vector<float> left(spectrum::FineFrameSize,0.f),right(spectrum::FineFrameSize,0.f);std::size_t head=0;
        std::vector<float> frameLeft,frameRight;
        CoarseMeter coarse;
        EndpointRoute route;ComPtr<IMMDevice> device;std::wstring deviceId;
        std::uint64_t observedRevision=0;
        Stream stream;bool open=false;
        auto lastData=std::chrono::steady_clock::now()-IdleAfter,nextOpen=std::chrono::steady_clock::now();
        auto nextRouteCheck=nextOpen;
        int tier=-1;
        const auto clearSamples=[&](const auto& now){
            std::fill(left.begin(),left.end(),0.f);std::fill(right.begin(),right.end(),0.f);
            head=0;coarse.Reset();lastData=now-IdleAfter-Interval;idle=false;
        };
        std::unique_lock lock(mutex);
        while(!stop){
            if(!active){
                latest={};
                lock.unlock();stream.Close();open=false;device.Reset();deviceId.clear();
                tier=-1;clearSamples(std::chrono::steady_clock::now());
                lock.lock();
                wake.wait(lock,[this]{return stop||active;});
                if(stop)break;
                nextOpen=nextRouteCheck=std::chrono::steady_clock::now();
            }
            lock.unlock();
            const auto now=std::chrono::steady_clock::now();
            const auto revision=route.signal->revision.load(std::memory_order_relaxed);
            if(now>=nextRouteCheck||revision!=observedRevision){
                // Observe before querying: a change during discovery/open must
                // still trigger another check on the next iteration.
                observedRevision=revision;nextRouteCheck=now+RouteCheckInterval;
                ComPtr<IMMDevice> current;std::wstring currentId;
                if(route.Default(current,currentId)){
                    if(currentId!=deviceId){
                        stream.Close();open=false;clearSamples(now);nextOpen=now;
                    }
                    device=std::move(current);deviceId=std::move(currentId);
                } else {
                    if(open||!deviceId.empty()){stream.Close();open=false;clearSamples(now);}
                    device.Reset();deviceId.clear();
                }
            }
            if(!open&&device&&now>=nextOpen){
                open=stream.Open(device.Get());
                if(!open){stream.Close();nextOpen=now+std::chrono::seconds(2);}
            }
            const auto bars=std::max<std::size_t>(1,demand.load(std::memory_order_relaxed));
            const int wanted=bars<=8?0:(bars<=64?1:2);
            if(wanted!=tier){tier=wanted;clearSamples(now);}
            if(tier==0)coarse.Configure(stream.rate?stream.rate:48000);
            bool heard=false,lost=false;
            while(open){
                UINT32 packet=0;
                HRESULT hr=stream.capture->GetNextPacketSize(&packet);
                if(FAILED(hr)){lost=true;break;}
                if(!packet)break;
                BYTE* data=nullptr;UINT32 frames=0;DWORD flags=0;
                hr=stream.capture->GetBuffer(&data,&frames,&flags,nullptr,nullptr);
                if(FAILED(hr)){lost=true;break;}
                const bool silent=(flags&AUDCLNT_BUFFERFLAGS_SILENT)!=0;
                const auto sample=[&](UINT32 i,unsigned c){
                    if(stream.floating){float v;std::memcpy(&v,data+(i*stream.channels+c)*4,4);return v;}
                    std::int16_t v;std::memcpy(&v,data+(i*stream.channels+c)*2,2);return static_cast<float>(v)/32768.f;
                };
                for(UINT32 i=0;i<frames;++i){
                    const float l=silent?0.f:sample(i,0);
                    const float r=silent?0.f:sample(i,stream.channels>1?1:0);
                    if(!silent&&std::max(std::fabs(l),std::fabs(r))>AudibleSamplePeak)heard=true;
                    if(tier==0)coarse.Push((l+r)*.5f);
                    else {
                        left[head]=l;right[head]=r;
                        head=(head+1)%left.size();
                    }
                }
                hr=stream.capture->ReleaseBuffer(frames);
                if(FAILED(hr)){lost=true;break;}
            }
            // Device changed or vanished: reopen the new default shortly.
            if(lost){stream.Close();open=false;clearSamples(now);heard=false;nextOpen=now+std::chrono::milliseconds(500);}
            if(heard)lastData=now;
            const bool silentNow=now-lastData>SilenceAfter;
            if(silentNow){
                std::fill(left.begin(),left.end(),0.f);std::fill(right.begin(),right.end(),0.f);
                coarse.Reset();
            }
            const bool audible=now-lastData<=IdleAfter;
            if(audible||!idle){
                Frame next;
                next.sampleRate=stream.rate?stream.rate:48000;
                if(tier==0){
                    next.levels=audible&&!silentNow?ExpandCoarse(coarse.Levels(),bars):std::vector<float>(bars,0.f);
                } else {
                    const std::size_t n=tier==1?spectrum::MediumFrameSize:spectrum::FineFrameSize;
                    if(silentNow){
                        // Silent loopback packets are still delivered; settle the
                        // bars without running two FFTs over zeros every tick.
                        next.left.assign(n/2,0.f);next.right.assign(n/2,0.f);
                    } else {
                        frameLeft.resize(n);frameRight.resize(n);
                        const std::size_t start=(head+left.size()-n)%left.size();
                        for(std::size_t i=0;i<n;++i){
                            frameLeft[i]=left[(start+i)%left.size()];
                            frameRight[i]=right[(start+i)%right.size()];
                        }
                        spectrum::Magnitudes(frameLeft.data(),n,next.left);
                        spectrum::Magnitudes(frameRight.data(),n,next.right);
                        // Beat-transient envelope: newest ~21 ms of raw samples,
                        // independent of the FFT window's centre (half-window lag).
                        const std::size_t envN=std::min<std::size_t>(1024,left.size());
                        double envSum=0.0;
                        for(std::size_t i=0;i<envN;++i){
                            const std::size_t idx=(head+left.size()-1-i)%left.size();
                            const double m=0.5*(static_cast<double>(left[idx])+static_cast<double>(right[idx]));
                            envSum+=m*m;
                        }
                        next.envelope=static_cast<float>(std::sqrt(envSum/static_cast<double>(envN)));
                    }
                }
                {std::lock_guard guard(mutex);latest=std::move(next);}
                // One last frame of silence lets the bars settle, then rest.
                idle=!audible;
                if(notify)notify();
            }
            lock.lock();
            wake.wait_for(lock,Interval,[this]{return stop||!active;});
        }
        lock.unlock();
        stream.Close();device.Reset();route.Close();
        if(com)CoUninitialize();
    }
    std::function<void()> notify;
    mutable std::mutex mutex;std::condition_variable wake;bool stop=false,idle=false,active=true;
    std::atomic<std::size_t> demand{40};
    Frame latest;std::thread worker;
};
SpectrumCapture::SpectrumCapture(std::function<void()> notify):state_(std::make_unique<State>(std::move(notify))){}
SpectrumCapture::~SpectrumCapture()=default;
bool SpectrumCapture::Start(){return state_->Start();}
void SpectrumCapture::SetActive(bool active){
    {std::lock_guard lock(state_->mutex);state_->active=active;}
    state_->wake.notify_all();
}
void SpectrumCapture::SetDemand(std::size_t bars){state_->demand.store(bars,std::memory_order_relaxed);}
void SpectrumCapture::Stop(){state_->Stop();}
bool SpectrumCapture::Running()const{return state_->worker.joinable();}
SpectrumCapture::Frame SpectrumCapture::Latest()const{std::lock_guard lock(state_->mutex);return state_->latest;}
}
