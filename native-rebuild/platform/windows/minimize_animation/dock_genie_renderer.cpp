#include "dock_genie_renderer.h"
#include "dock_genie_packet.h"
#include "dock_genie_shaders.h"
#include "platform/windows/dock/dock_animation_targets.h"
#include <windowsx.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <vector>
#include <cmath>

namespace lume::platform::windows::dock_genie {
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using namespace minimize_detail;
namespace {
constexpr UINT_PTR RecoveryTimer = 0x474e31;
constexpr UINT CheckGraphicsMessage = WM_APP + 24;
struct Constants { float window[4], icon[4], canvas[2], progress, edge, zoom, pad[3]; };
bool ValidRect(RECT r) {
    return r.left >= -100000 && r.top >= -100000 && r.right <= 100000 && r.bottom <= 100000 &&
           r.right > r.left && r.bottom > r.top;
}
struct UnmapControl {
    void operator()(SharedControl* state) const noexcept {UnmapViewOfFile(state);}
};
using CompanionView=std::unique_ptr<SharedControl,UnmapControl>;
bool ActiveSource(SharedControl& state,DWORD pid) {
    if (!Read(state.enabled) || !Read(state.dockOnly) ||
        (state.targetProcess && static_cast<DWORD>(state.targetProcess)!=pid)) return false;
    return std::any_of(std::begin(state.processes),std::end(state.processes),[pid](auto& lease) {
        return Read(lease.pid)==static_cast<LONG>(pid) && (Read(lease.entries)>0 || Read(lease.workers)>0);
    });
}
struct Playback {
    CompanionView companion;
    SharedControl* control=nullptr;
    HWND ghost=nullptr, source=nullptr;
    HMONITOR monitor=nullptr;
    Motion motion{};
    int duration=450;
    Clock::time_point start, lastFrame{};
    Constants constants{};
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11RenderTargetView> output;
    ComPtr<ID3D11ShaderResourceView> image;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    ~Playback() { if (ghost && IsWindow(ghost)) DestroyWindow(ghost); }
};
LRESULT CALLBACK OverlayProc(HWND hwnd,UINT message,WPARAM w,LPARAM l) {
    if (message==WM_NCCREATE) SetWindowLongPtrW(hwnd,GWLP_USERDATA,
        reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    if (message==WM_NCHITTEST) return HTTRANSPARENT;
    if (message==WM_ERASEBKGND) return 1;
    if (message==WM_PAINT) {
        ValidateRect(hwnd,nullptr);
        PostMessageW(reinterpret_cast<HWND>(GetWindowLongPtrW(hwnd,GWLP_USERDATA)),CheckGraphicsMessage,0,0);
        return 0;
    }
    return DefWindowProcW(hwnd,message,w,l);
}
}

struct Renderer::Impl {
    SharedControl* state=nullptr;
    std::wstring companionControl;
    HWND receiver=nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDCompositionDevice> composition;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> parameters;
    ComPtr<ID3D11Device4> deviceNotifications;
    HANDLE deviceRemovedEvent=nullptr;
    DWORD deviceRemovedCookie=0;
    bool registeredNotification=false, recovering=false;
    UINT retryDelay=100;
#ifdef LUME_GENIE_TESTING
    struct Failure { HRESULT result=S_OK; unsigned remaining=0; };
    std::array<Failure,5> failures{};
    unsigned deviceGeneration=0;
#endif
    std::vector<std::unique_ptr<Playback>> playing;
    HRESULT Result(GraphicsStage stage,HRESULT result) {
#ifdef LUME_GENIE_TESTING
        auto& failure=failures[static_cast<unsigned>(stage)];
        if (SUCCEEDED(result) && failure.remaining) {--failure.remaining;return failure.result;}
#else
        (void)stage;
#endif
        return result;
    }
    CompanionView OpenCompanion(DWORD pid) {
        // Open only for a companion submission. The view stays with the
        // playback so its completion counter remains valid during teardown.
        if (companionControl.empty()) return {};
        HANDLE mapping=OpenFileMappingW(FILE_MAP_WRITE,FALSE,companionControl.c_str());
        if (!mapping) return {};
        CompanionView peer(static_cast<SharedControl*>(
            MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(SharedControl))));
        CloseHandle(mapping);
        if (!peer || peer->version!=ProtocolVersion || peer->size!=sizeof(SharedControl) ||
            peer->ownerPid!=state->ownerPid || peer->ownerTimeLow!=state->ownerTimeLow ||
            peer->ownerTimeHigh!=state->ownerTimeHigh || peer->targetThread!=state->targetThread ||
            peer->targetProcess!=state->targetProcess || RendererWindow(*peer)!=receiver ||
            !ActiveSource(*peer,pid)) return {};
        return peer;
    }
    ~Impl() {
        if (state) InterlockedExchange(&state->rendererWindow,0);
        if (receiver) KillTimer(receiver,RecoveryTimer);
        ClearDevice();
        if (receiver) DestroyWindow(receiver);
        if (deviceRemovedEvent) CloseHandle(deviceRemovedEvent);
    }
    void ClearPipeline() {
        if (context) {context->ClearState();context->Flush();}
        parameters.Reset();raster.Reset();sampler.Reset();ps.Reset();vs.Reset();
        composition.Reset();factory.Reset();
    }
    void ClearDevice() {
        // Removing every overlay lets each target's existing worker release
        // its own cloak. The receiver and both hosts' IPC remain unchanged.
        playing.clear();
        ClearPipeline();
        if (registeredNotification) deviceNotifications->UnregisterDeviceRemoved(deviceRemovedCookie);
        registeredNotification=false;
        deviceNotifications.Reset();
        context.Reset();
        device.Reset();
        if (deviceRemovedEvent) ResetEvent(deviceRemovedEvent);
    }
    bool Healthy() {
        if (!device || FAILED(Result(GraphicsStage::DeviceStatus,device->GetDeviceRemovedReason()))) return false;
        if (factory && !factory->IsCurrent()) return false;
        BOOL valid=TRUE;
        return !composition || (SUCCEEDED(Result(GraphicsStage::CompositionStatus,
            composition->CheckDeviceState(&valid))) && valid);
    }
    void RequestRecovery() {
        if (!recovering) {
            recovering=true;
            retryDelay=100;
            ClearDevice();
            // Finish the failed submission before recreating a driver device.
            // A caller awaiting its first frame retains normal Windows behavior.
            if (receiver) SetTimer(receiver,RecoveryTimer,1,nullptr);
        }
    }
    void RetryDevice() {
        KillTimer(receiver,RecoveryTimer);
        if (!recovering) return;
        if (CreateDevice() && CreateFrameResources()) {
            recovering=false;
            retryDelay=100;
            OutputDebugStringW(L"Lume Genie graphics recovered\n");
            return;
        }
        ClearDevice();
        SetTimer(receiver,RecoveryTimer,retryDelay,nullptr);
        retryDelay=std::min<UINT>(retryDelay*2,5000);
    }
    void Idle() {
        // D3D keeps bound resources alive after their playback is destroyed.
        if (playing.empty() && context) {context->ClearState();context->Flush();}
    }
    bool CreateDevice() {
        if (FAILED(Result(GraphicsStage::CreateDevice,S_OK))) return false;
        D3D_FEATURE_LEVEL level{};
        if (FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&device,&level,&context)) &&
            FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&device,&level,&context))) return false;
        // Windows versions without this optional interface still check device
        // and composition state before every submission and active frame.
        if (deviceRemovedEvent && SUCCEEDED(device.As(&deviceNotifications)))
            registeredNotification=SUCCEEDED(deviceNotifications->RegisterDeviceRemovedEvent(
                deviceRemovedEvent,&deviceRemovedCookie));
#ifdef LUME_GENIE_TESTING
        ++deviceGeneration;
#endif
        return true;
    }
    bool CreateFrameResources() {
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))) ||
            FAILED(DCompositionCreateDevice(dxgi.Get(),IID_PPV_ARGS(&composition)))) return false;
        if (FAILED(device->CreateVertexShader(shaders::VertexShader,sizeof(shaders::VertexShader),nullptr,&vs)) ||
            FAILED(device->CreatePixelShader(shaders::PixelShader,sizeof(shaders::PixelShader),nullptr,&ps))) return false;
        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth=sizeof(Constants); buffer.Usage=D3D11_USAGE_DEFAULT;
        buffer.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SAMPLER_DESC sample{};
        sample.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sample.AddressU=sample.AddressV=sample.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sample.MaxLOD=D3D11_FLOAT32_MAX; sample.ComparisonFunc=D3D11_COMPARISON_NEVER;
        D3D11_RASTERIZER_DESC rasterDesc{};
        rasterDesc.CullMode=D3D11_CULL_NONE; rasterDesc.FillMode=D3D11_FILL_SOLID;
        rasterDesc.DepthClipEnable=TRUE;
        return SUCCEEDED(device->CreateBuffer(&buffer,nullptr,&parameters)) &&
               SUCCEEDED(device->CreateSamplerState(&sample,&sampler)) &&
               SUCCEEDED(device->CreateRasterizerState(&rasterDesc,&raster));
    }
    bool Draw(Playback& a,float fraction) {
        const bool outgoing=a.motion==Motion::Close || a.motion==Motion::Minimize;
        a.constants.progress=outgoing ? fraction : 1.f-fraction;
        if (a.motion==Motion::Launch) {
            // Newly created frames settle in place. A concave progress curve
            // feeds the existing zoom shader; only a restore travels from Dock.
            a.constants.progress *= a.constants.progress;
            const float fade = std::min(1.f, fraction * 1.5f);
            const BYTE alpha = static_cast<BYTE>(std::max(1L,std::lround(255 * fade * fade * (3 - 2 * fade))));
            if (!SetLayeredWindowAttributes(a.ghost,0,alpha,LWA_ALPHA)) return false;
        }
        context->UpdateSubresource(parameters.Get(),0,nullptr,&a.constants,0,0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetShader(vs.Get(),nullptr,0);
        context->PSSetShader(ps.Get(),nullptr,0);
        context->VSSetConstantBuffers(0,1,parameters.GetAddressOf());
        context->PSSetConstantBuffers(0,1,parameters.GetAddressOf());
        context->PSSetShaderResources(0,1,a.image.GetAddressOf());
        context->PSSetSamplers(0,1,sampler.GetAddressOf());
        context->OMSetRenderTargets(1,a.output.GetAddressOf(),nullptr);
        context->RSSetState(raster.Get());
        D3D11_VIEWPORT viewport{0,0,a.constants.canvas[0],a.constants.canvas[1],0,1};
        context->RSSetViewports(1,&viewport);
        constexpr float clear[4]{};
        context->ClearRenderTargetView(a.output.Get(),clear);
        context->Draw(194,0);
        if (FAILED(Result(GraphicsStage::Present,a.chain->Present(0,0)))) return false;
        InterlockedIncrement(&a.control->dockFrames);
        return true;
    }
    HWND Submit(HWND source,const COPYDATASTRUCT* data) {
        if (!Read(state->enabled) || !Read(state->dockOnly) || !IsWindow(source) || !data ||
            data->dwData!=SnapshotMessage || !data->lpData || data->cbData<sizeof(Packet)) return nullptr;
        DWORD pid=0;
        GetWindowThreadProcessId(source,&pid);
        CompanionView companion;
        if (!ActiveSource(*state,pid)) {
            companion=OpenCompanion(pid);
            if (!companion) return nullptr;
        }
        Packet packet{};
        std::memcpy(&packet,data->lpData,sizeof(packet));
        if (!ValidRect(packet.window) || !ValidRect(packet.destination) || packet.edge<0 || packet.edge>3 ||
            packet.motion>Motion::Zoom) return nullptr;
        const auto w=packet.window.right-packet.window.left,h=packet.window.bottom-packet.window.top;
        const auto bytes=minimize_animation::SnapshotBytes(w,h);
        if (!bytes || data->cbData!=sizeof(Packet)+bytes) return nullptr;
        RECT canvas{};
        if (packet.motion==Motion::Launch) canvas=packet.window;
        else UnionRect(&canvas,&packet.window,&packet.destination);
        const int width=canvas.right-canvas.left,height=canvas.bottom-canvas.top;
        if (!minimize_animation::SnapshotBytes(width,height,minimize_animation::MaxCanvasBytes)) return nullptr;
        if (recovering) return nullptr;
        if (!Healthy()) {RequestRecovery();return nullptr;}
        playing.erase(std::remove_if(playing.begin(),playing.end(),
            [source](const auto& current){return current->source==source;}),playing.end());
        if (playing.size()>=4) return nullptr;
        if (!composition && !CreateFrameResources()) {RequestRecovery();return nullptr;}
        struct ScheduleIdle {
            Impl& self;
            ~ScheduleIdle() {self.Idle();}
        } schedule{*this};
        auto a=std::make_unique<Playback>();
        a->companion=std::move(companion);
        a->control=a->companion ? a->companion.get() : state;
        a->source=source; a->motion=packet.motion; a->duration=Read(a->control->durationMs);
        a->monitor=MonitorFromWindow(source,MONITOR_DEFAULTTONEAREST);
        a->ghost=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|
            WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TRANSPARENT,OverlayClass,L"LumeDockGenie",WS_POPUP,canvas.left,canvas.top,
            width,height,nullptr,nullptr,GetModuleHandleW(nullptr),receiver);
        if (!a->ghost || !SetLayeredWindowAttributes(a->ghost,0,255,LWA_ALPHA)) return nullptr;
        auto relative=[&](RECT rect,float (&values)[4]) {
            values[0]=float(rect.left-canvas.left); values[1]=float(rect.top-canvas.top);
            values[2]=float(rect.right-rect.left); values[3]=float(rect.bottom-rect.top);
        };
        relative(packet.window,a->constants.window); relative(packet.destination,a->constants.icon);
        a->constants.edge=float(packet.edge); a->constants.zoom=packet.motion==Motion::Zoom;
        if (packet.motion==Motion::Launch) {
            // Opening uses a shorter motion than the full minimize/restore.
            a->duration=std::max(50, a->duration/2);
            a->constants.zoom=1.f;
            a->constants.icon[0]=w*.035f; a->constants.icon[1]=h*.035f;
            a->constants.icon[2]=w*.93f;  a->constants.icon[3]=h*.93f;
        }
        a->constants.canvas[0]=float(width); a->constants.canvas[1]=float(height);
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width=w; texture.Height=h; texture.MipLevels=texture.ArraySize=texture.SampleDesc.Count=1;
        texture.Format=DXGI_FORMAT_B8G8R8A8_UNORM; texture.Usage=D3D11_USAGE_IMMUTABLE;
        texture.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initial{static_cast<const BYTE*>(data->lpData)+sizeof(Packet),UINT(w*4),0};
        ComPtr<ID3D11Texture2D> picture,back;
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width=width; desc.Height=height; desc.Format=texture.Format; desc.SampleDesc.Count=1;
        desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.BufferCount=2;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
        desc.Scaling=DXGI_SCALING_STRETCH;
        if (FAILED(device->CreateTexture2D(&texture,&initial,&picture)) ||
            FAILED(device->CreateShaderResourceView(picture.Get(),nullptr,&a->image)) ||
            FAILED(factory->CreateSwapChainForComposition(device.Get(),&desc,nullptr,&a->chain)) ||
            FAILED(a->chain->GetBuffer(0,IID_PPV_ARGS(&back))) ||
            FAILED(device->CreateRenderTargetView(back.Get(),nullptr,&a->output)) ||
            FAILED(composition->CreateTargetForHwnd(a->ghost,TRUE,&a->target)) ||
            FAILED(composition->CreateVisual(&a->visual)) ||
            FAILED(a->visual->SetContent(a->chain.Get())) || FAILED(a->target->SetRoot(a->visual.Get())) ||
            !Draw(*a,0) || FAILED(Result(GraphicsStage::Commit,composition->Commit())) ||
            FAILED(composition->WaitForCommitCompletion())) {
            a.reset();
            RequestRecovery();
            return nullptr;
        }
        ShowWindow(a->ghost,SW_SHOWNOACTIVATE);
        a->start=Clock::now();
        const auto hwnd=a->ghost;
        playing.push_back(std::move(a));
        return hwnd;
    }
    static LRESULT CALLBACK Receive(HWND hwnd,UINT message,WPARAM w,LPARAM l) {
        if (message==WM_NCCREATE) SetWindowLongPtrW(hwnd,GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        auto* self=reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if (self && message==WM_TIMER && w==RecoveryTimer) {
            self->RetryDevice();return 0;
        }
        if (self && (message==WM_DWMCOMPOSITIONCHANGED ||
            (message==WM_POWERBROADCAST && (w==PBT_APMRESUMEAUTOMATIC || w==PBT_APMRESUMESUSPEND)))) {
            self->RequestRecovery();return 0;
        }
        if (self && (message==WM_DISPLAYCHANGE || message==CheckGraphicsMessage)) {
            if (!self->recovering && !self->Healthy()) self->RequestRecovery();
            return 0;
        }
        if (message==CancelPlayback) {
            if (self) {
                auto& list=self->playing;
                list.erase(std::remove_if(list.begin(),list.end(),[&](const auto& a) {
                    return a->source==reinterpret_cast<HWND>(w) && a->ghost==reinterpret_cast<HWND>(l);
                }),list.end());
                self->Idle();
            }
            return 0;
        }
        if (message==WM_COPYDATA) {
            try {return self ? HandleToLong(self->Submit(reinterpret_cast<HWND>(w),
                reinterpret_cast<const COPYDATASTRUCT*>(l))) : 0;} catch (...) {return 0;}
        }
        return DefWindowProcW(hwnd,message,w,l);
    }
};
Renderer::Renderer():impl_(std::make_unique<Impl>()) {}
Renderer::~Renderer()=default;
bool Renderer::Start(SharedControl& state,std::wstring companionControl) {
    impl_->state=&state;
    impl_->companionControl=std::move(companionControl);
    impl_->deviceRemovedEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    WNDCLASSW wc{}; wc.lpfnWndProc=OverlayProc; wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=OverlayClass;
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    wc.lpfnWndProc=Impl::Receive;
    wc.lpszClassName=L"LumeDockGenieReceiver";
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    // A hidden tool window receives DWM, display and resume broadcasts.
    // Message-only windows do not receive those system notifications.
    impl_->receiver=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,wc.lpszClassName,L"",
        WS_POPUP,0,0,0,0,nullptr,nullptr,wc.hInstance,impl_.get());
    InterlockedExchange(&state.rendererPid,static_cast<LONG>(GetCurrentProcessId()));
    InterlockedExchange(&state.rendererWindow,HandleToLong(impl_->receiver));
    if (!impl_->receiver) return false;
    // Warm the driver outside a target's first-frame timeout. A temporarily
    // unavailable graphics stack at sign-in must not disable all later use.
    if (!impl_->CreateDevice()) impl_->RequestRecovery();
    return true;
}
bool Renderer::Playing() const {return !impl_->playing.empty();}
HANDLE Renderer::DeviceRemovedEvent() const {return impl_->deviceRemovedEvent;}
void Renderer::DeviceRemoved() {impl_->RequestRecovery();}
#ifdef LUME_GENIE_TESTING
void Renderer::FailForTest(GraphicsStage stage,HRESULT result,unsigned count) {
    impl_->failures[static_cast<unsigned>(stage)]={result,count};
}
unsigned Renderer::DeviceGenerationForTest() const {return impl_->deviceGeneration;}
bool Renderer::RecoveringForTest() const {return impl_->recovering;}
#endif
void Renderer::Frame() {
    if (impl_->recovering) return;
    if (!impl_->Healthy()) {impl_->RequestRecovery();return;}
    const auto now=Clock::now();
    auto& plays=impl_->playing;
    bool failed=false;
    plays.erase(std::remove_if(plays.begin(),plays.end(),[&](auto& a) {
        if (!IsWindow(a->ghost)) return true;
        if (a->lastFrame==Clock::time_point{}) {
            const float t=std::chrono::duration<float,std::milli>(now-a->start).count()/a->duration;
            if (!impl_->Draw(*a,std::clamp(t,0.f,1.f))) {failed=true;return true;}
            if (t<1) return false;
            if (a->motion!=Motion::Minimize && a->motion!=Motion::Close &&
                SetPropW(a->ghost,LastFrameProperty,reinterpret_cast<HANDLE>(1))) {
                a->lastFrame=now;
                return false;
            }
        } else {
            // Keep the last full-size texture until the real surface is back
            // in composition, including when the UI thread resumes late.
            DWORD cloaked=0;
            if (now-a->lastFrame<std::chrono::milliseconds(100) &&
                SUCCEEDED(DwmGetWindowAttribute(a->source,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked)
                return false;
        }
        if (a->motion==Motion::Restore || a->motion==Motion::Launch)
            dock_animation::RecordOpening(a->source,static_cast<DWORD>(a->control->ownerPid),a->monitor);
        InterlockedIncrement(&a->control->dockCompleted);
        return true;
    }),plays.end());
    if (failed) impl_->RequestRecovery();
    else impl_->Idle();
}
}
