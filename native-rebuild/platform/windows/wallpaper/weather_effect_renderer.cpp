#include "platform/windows/wallpaper/weather_effect_renderer.h"
#include "platform/windows/wallpaper/weather_effect_shader.h"

#include "platform/windows/lume_window_ids.h"
#include "platform/windows/widget_ui/desktop_level.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dcomp.h>
#include <d3dcompiler.h>
#include <objbase.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace lume::platform::windows::wallpaper {
namespace {

using Microsoft::WRL::ComPtr;

constexpr wchar_t kOverlayClass[] = L"LumeWeatherEffectOverlay";
constexpr wchar_t kOverlayTitle[] = L"Lume Weather Effect";
constexpr double kFrameIntervalMs = 1000.0 / 60.0;
constexpr double kPolicyIntervalMs = 150.0;
constexpr double kMonitorPollMs = 1000.0;
constexpr double kFadeInMs = 350.0;

constexpr DWORD kOverlayExStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE |
                                  WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW;

struct alignas(16) WeatherConstants {
    float resolutionX = 0, resolutionY = 0;
    float pixelX = 0, pixelY = 0;
    float time = 0, mode = 0, intensity = 1, speed = 1;
    float wind = 0, opacity = 1, pad0 = 0, pad1 = 0;
    float color[4]{};
};

bool CoversMonitor(const RECT& rect, const RECT& monitor) {
    return rect.left <= monitor.left + 2 && rect.top <= monitor.top + 2 &&
           rect.right >= monitor.right - 2 && rect.bottom >= monitor.bottom - 2;
}

double NowMilliseconds() {
    static const LARGE_INTEGER frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return value;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * 1000.0 /
           static_cast<double>(frequency.QuadPart);
}

}  // namespace

struct WeatherEffectOverlay::Impl {
    struct MonitorInfo {
        HMONITOR monitor = nullptr;
        RECT bounds{};
    };

    struct Graphics {
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        ComPtr<IDXGIFactory2> factory;
        ComPtr<IDCompositionDevice> composition;
        ComPtr<ID3D11VertexShader> vertexShader;
        ComPtr<ID3D11PixelShader> pixelShader;
        ComPtr<ID3D11Buffer> constants;
        ComPtr<ID3D11RasterizerState> rasterizer;
    };

    struct Surface {
        Impl* owner = nullptr;
        RECT bounds{};
        int width = 0, height = 0;
        HWND window = nullptr;
        ComPtr<IDXGISwapChain3> chain;
        ComPtr<IDCompositionTarget> target;
        ComPtr<IDCompositionVisual> visual;
        ComPtr<ID3D11RenderTargetView> targetView;
        HANDLE latency = nullptr;
        double fadeStart = 0;
    };

    HINSTANCE instance = GetModuleHandleW(nullptr);
    std::thread worker;
    HANDLE stopEvent = nullptr;
    HANDLE wakeEvent = nullptr;
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> running{false};
    std::atomic<bool> topologyDirty{false};
    std::atomic<std::uint64_t> settingsVersion{1};

    std::mutex settingsMutex;
    lume::wallpaper::WeatherEffectSettings pendingSettings;
    std::mutex errorMutex;
    std::wstring error;

    void SetError(std::wstring value) {
        std::lock_guard<std::mutex> lock(errorMutex);
        error = std::move(value);
    }

    lume::wallpaper::WeatherEffectSettings LoadSettings(std::uint64_t& seen) {
        const auto version = settingsVersion.load(std::memory_order_acquire);
        if (version == seen) return {};
        std::lock_guard<std::mutex> lock(settingsMutex);
        seen = version;
        return pendingSettings;
    }

    static LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
            auto* surface = static_cast<Surface*>(create->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(surface));
        }
        auto* surface = reinterpret_cast<Surface*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_ERASEBKGND) return 1;
        if (surface && surface->owner && message == desktop_level::Message()) {
            desktop_level::Place(window, true, false);
            return 0;
        }
        if (surface && surface->owner &&
            (message == WM_DISPLAYCHANGE || message == WM_DPICHANGED ||
             message == WM_SETTINGCHANGE ||
             (message == WM_POWERBROADCAST &&
              (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND)))) {
            surface->owner->topologyDirty.store(true, std::memory_order_release);
            if (surface->owner->wakeEvent) SetEvent(surface->owner->wakeEvent);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    bool InitializeGraphics(Graphics& graphics, std::wstring& errorText) {
        graphics = {};
        ComPtr<IDXGIFactory1> factory1;
        HRESULT result = CreateDXGIFactory1(IID_PPV_ARGS(factory1.GetAddressOf()));
        if (SUCCEEDED(result)) result = factory1.As(&graphics.factory);
        if (FAILED(result)) {
            errorText = L"weather overlay: DXGI factory unavailable";
            return false;
        }

        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL selected{};
        result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION,
            graphics.device.GetAddressOf(), &selected, graphics.context.GetAddressOf());
        if (FAILED(result)) {
            result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels + 1, 1, D3D11_SDK_VERSION,
                graphics.device.GetAddressOf(), &selected, graphics.context.GetAddressOf());
        }
        if (FAILED(result)) {
            errorText = L"weather overlay: D3D11 hardware device unavailable";
            return false;
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        result = graphics.device.As(&dxgiDevice);
        if (SUCCEEDED(result)) {
            result = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(graphics.composition.GetAddressOf()));
        }
        if (FAILED(result)) {
            errorText = L"weather overlay: DirectComposition unavailable";
            graphics = {};
            return false;
        }

        const auto compile = [&](const char* entry, const char* profile, ComPtr<ID3DBlob>& blob) {
            ComPtr<ID3DBlob> errors;
            const HRESULT compileResult = D3DCompile(WeatherEffectShaderSource,
                sizeof(WeatherEffectShaderSource) - 1, nullptr, nullptr, nullptr, entry, profile,
                D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS, 0, &blob, &errors);
            if (SUCCEEDED(compileResult)) return true;
            errorText = L"weather overlay: shader compile failed";
            if (errors && errors->GetBufferPointer()) {
                errorText.push_back(L':');
                const auto* text = static_cast<const char*>(errors->GetBufferPointer());
                for (SIZE_T index = 0; index < errors->GetBufferSize() && text[index]; ++index)
                    errorText.push_back(static_cast<wchar_t>(static_cast<unsigned char>(text[index])));
            }
            return false;
        };

        ComPtr<ID3DBlob> vertexBlob, pixelBlob;
        if (!compile("VSMain", "vs_5_0", vertexBlob) || !compile("PSMain", "ps_5_0", pixelBlob))
            return false;
        if (FAILED(graphics.device->CreateVertexShader(vertexBlob->GetBufferPointer(),
                vertexBlob->GetBufferSize(), nullptr, graphics.vertexShader.GetAddressOf())) ||
            FAILED(graphics.device->CreatePixelShader(pixelBlob->GetBufferPointer(),
                pixelBlob->GetBufferSize(), nullptr, graphics.pixelShader.GetAddressOf()))) {
            errorText = L"weather overlay: shader creation failed";
            return false;
        }

        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth = sizeof(WeatherConstants);
        buffer.Usage = D3D11_USAGE_DYNAMIC;
        buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(graphics.device->CreateBuffer(&buffer, nullptr, graphics.constants.GetAddressOf()))) {
            errorText = L"weather overlay: constant buffer creation failed";
            return false;
        }

        D3D11_RASTERIZER_DESC rasterizer{};
        rasterizer.FillMode = D3D11_FILL_SOLID;
        rasterizer.CullMode = D3D11_CULL_NONE;
        rasterizer.DepthClipEnable = FALSE;
        rasterizer.ScissorEnable = FALSE;
        rasterizer.MultisampleEnable = FALSE;
        rasterizer.AntialiasedLineEnable = FALSE;
        if (FAILED(graphics.device->CreateRasterizerState(&rasterizer, graphics.rasterizer.GetAddressOf()))) {
            errorText = L"weather overlay: rasterizer creation failed";
            return false;
        }
        return true;
    }

    static bool RegisterWindowClass(HINSTANCE module) {
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = &Impl::WindowProcedure;
        windowClass.hInstance = module;
        windowClass.lpszClassName = kOverlayClass;
        if (RegisterClassW(&windowClass)) return true;
        return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }

    bool CreateSurface(Graphics& graphics, const MonitorInfo& monitor, double fadeStart,
                       std::unique_ptr<Surface>& output, std::wstring& errorText) {
        auto fail = [&](const wchar_t* stage, HRESULT code) {
            wchar_t buffer[192]{};
            swprintf_s(buffer, L"weather overlay: %s failed (0x%08lX)", stage,
                       static_cast<unsigned long>(code));
            errorText = buffer;
        };
        auto failWin32 = [&](const wchar_t* stage, DWORD code) {
            wchar_t buffer[192]{};
            swprintf_s(buffer, L"weather overlay: %s failed (win32=%lu)", stage,
                       static_cast<unsigned long>(code));
            errorText = buffer;
        };
        auto surface = std::make_unique<Surface>();
        surface->owner = this;
        surface->bounds = monitor.bounds;
        surface->width = static_cast<int>(monitor.bounds.right - monitor.bounds.left);
        surface->height = static_cast<int>(monitor.bounds.bottom - monitor.bounds.top);
        if (surface->width <= 0 || surface->height <= 0) {
            errorText = L"weather overlay: monitor bounds invalid";
            return false;
        }

        surface->window = CreateWindowExW(kOverlayExStyle, kOverlayClass, kOverlayTitle, WS_POPUP,
            monitor.bounds.left, monitor.bounds.top, surface->width, surface->height,
            nullptr, nullptr, instance, surface.get());
        if (!surface->window) {
            failWin32(L"create window", GetLastError());
            return false;
        }
        if (!SetPropW(surface->window, lume::window_ids::DesktopWidgetProp,
                      reinterpret_cast<HANDLE>(1)) ||
            !SetPropW(surface->window, lume::window_ids::DesktopBottomProp,
                      reinterpret_cast<HANDLE>(1))) {
            failWin32(L"set window props", GetLastError());
            DestroyWindow(surface->window);
            return false;
        }
        SetWindowDisplayAffinity(surface->window, WDA_NONE);

        DXGI_SWAP_CHAIN_DESC1 description{};
        description.Width = static_cast<UINT>(surface->width);
        description.Height = static_cast<UINT>(surface->height);
        description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount = 2;
        description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        description.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        description.Scaling = DXGI_SCALING_STRETCH;
        description.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        ComPtr<IDXGISwapChain1> chain1;
        HRESULT result = graphics.factory->CreateSwapChainForComposition(
            graphics.device.Get(), &description, nullptr, chain1.GetAddressOf());
        if (FAILED(result)) {
            fail(L"swapchain creation", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = chain1.As(&surface->chain);
        if (FAILED(result)) {
            fail(L"swapchain query", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = surface->chain->SetMaximumFrameLatency(1);
        if (FAILED(result)) {
            fail(L"frame latency", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        surface->latency = surface->chain->GetFrameLatencyWaitableObject();
        if (!surface->latency) {
            failWin32(L"frame latency handle", GetLastError());
            DestroySurface(graphics, *surface);
            return false;
        }
        // D3D11's flip model rotates the view created for buffer 0 so it
        // always points at the current back buffer. Buffer 1 cannot be bound
        // as a render target directly (CreateRenderTargetView returns
        // E_INVALIDARG), so one view for buffer 0 is all that is needed.
        ComPtr<ID3D11Texture2D> buffer;
        result = surface->chain->GetBuffer(0, IID_PPV_ARGS(buffer.GetAddressOf()));
        if (FAILED(result)) {
            fail(L"swapchain buffer", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = graphics.device->CreateRenderTargetView(buffer.Get(), nullptr,
            surface->targetView.GetAddressOf());
        if (FAILED(result)) {
            fail(L"render target view", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = graphics.composition->CreateTargetForHwnd(
            surface->window, TRUE, surface->target.GetAddressOf());
        if (FAILED(result)) {
            fail(L"composition target", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = graphics.composition->CreateVisual(surface->visual.GetAddressOf());
        if (FAILED(result)) {
            fail(L"composition visual", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = surface->visual->SetContent(surface->chain.Get());
        if (FAILED(result)) {
            fail(L"composition content", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = surface->target->SetRoot(surface->visual.Get());
        if (FAILED(result)) {
            fail(L"composition root", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        result = graphics.composition->Commit();
        if (FAILED(result)) {
            fail(L"composition commit", result);
            DestroySurface(graphics, *surface);
            return false;
        }
        // A composition-target window renders through DWM using
        // WS_EX_NOREDIRECTIONBITMAP; adding WS_EX_LAYERED would divert it to
        // the GDI layered path and interfere with DirectComposition content.
        // Click-through comes from WS_EX_TRANSPARENT, matching the material
        // engine's glass windows.
        desktop_level::Place(surface->window, true, false);
        surface->fadeStart = fadeStart;
        output = std::move(surface);
        return true;
    }

    static void DestroySurface(Graphics& graphics, Surface& surface) {
        if (graphics.composition) {
            if (surface.visual) surface.visual->SetContent(nullptr);
            if (surface.target) surface.target->SetRoot(nullptr);
            if (surface.visual || surface.target) graphics.composition->Commit();
        }
        if (surface.window && IsWindow(surface.window)) DestroyWindow(surface.window);
        surface.window = nullptr;
        surface.latency = nullptr;
        surface.chain.Reset();
        surface.target.Reset();
        surface.visual.Reset();
        surface.targetView.Reset();
    }

    static void DestroyAll(Graphics& graphics, std::vector<std::unique_ptr<Surface>>& surfaces) {
        for (auto& surface : surfaces) DestroySurface(graphics, *surface);
        surfaces.clear();
    }

    static bool EnumerateMonitors(std::vector<MonitorInfo>& monitors) {
        std::vector<MonitorInfo> found;
        EnumDisplayMonitors(nullptr, nullptr,
            [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
                MONITORINFO info{sizeof(info)};
                if (GetMonitorInfoW(monitor, &info)) {
                    auto* list = reinterpret_cast<std::vector<MonitorInfo>*>(data);
                    list->push_back({monitor, info.rcMonitor});
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&found));
        if (found.empty()) return false;
        monitors = std::move(found);
        return true;
    }

    static bool SameMonitors(const std::vector<MonitorInfo>& left,
                             const std::vector<MonitorInfo>& right) {
        if (left.size() != right.size()) return false;
        for (const auto& item : left) {
            const bool present = std::any_of(right.begin(), right.end(), [&](const auto& other) {
                return EqualRect(&item.bounds, &other.bounds) != FALSE;
            });
            if (!present) return false;
        }
        return true;
    }

    static bool MonitorActive(const MonitorInfo& monitor, const window_layer::Context& context) {
        if (!IsRectEmpty(&context.foregroundBounds) &&
            CoversMonitor(context.foregroundBounds, monitor.bounds)) return false;
        for (const auto& covered : context.fullscreen) {
            if (CoversMonitor(covered, monitor.bounds)) return false;
        }
        return true;
    }

    static bool SurfaceBounds(const Surface& surface, const RECT& bounds) {
        return EqualRect(&surface.bounds, &bounds) != FALSE;
    }

    void ComputeActiveMonitors(const std::vector<MonitorInfo>& monitors,
                               std::vector<MonitorInfo>& active) {
        active.clear();
        const HWND host = desktop_level::Host();
        if (!host || !IsWindow(host) || !IsWindowVisible(host)) return;
        const auto context = window_layer::Capture();
        for (const auto& monitor : monitors) {
            if (MonitorActive(monitor, context)) active.push_back(monitor);
        }
    }

    void UpdateSurfaces(Graphics& graphics, std::vector<std::unique_ptr<Surface>>& surfaces,
                        const std::vector<MonitorInfo>& active) {
        for (auto it = surfaces.begin(); it != surfaces.end();) {
            const bool wanted = std::any_of(active.begin(), active.end(), [&](const auto& monitor) {
                return EqualRect(&(*it)->bounds, &monitor.bounds) != FALSE;
            });
            if (!wanted) {
                DestroySurface(graphics, **it);
                it = surfaces.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& monitor : active) {
            const bool present = std::any_of(surfaces.begin(), surfaces.end(), [&](const auto& surface) {
                return SurfaceBounds(*surface, monitor.bounds);
            });
            if (present) continue;
            std::unique_ptr<Surface> surface;
            std::wstring problem;
            if (CreateSurface(graphics, monitor, NowMilliseconds(), surface, problem)) {
                surfaces.push_back(std::move(surface));
            } else {
                SetError(problem);
            }
        }
    }

    bool Draw(Graphics& graphics, Surface& surface, double nowMs,
              const lume::wallpaper::WeatherEffectSettings& settings, double elapsedSeconds) {
        if (surface.latency) {
            const DWORD wait = WaitForSingleObject(surface.latency, 100);
            if (wait == WAIT_TIMEOUT) return true;
        }
        if (!surface.targetView) return false;
        ID3D11RenderTargetView* target = surface.targetView.Get();
        graphics.context->OMSetRenderTargets(1, &target, nullptr);
        D3D11_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(surface.width),
                                static_cast<float>(surface.height), 0.0f, 1.0f};
        graphics.context->RSSetViewports(1, &viewport);
        graphics.context->RSSetState(graphics.rasterizer.Get());
        const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        graphics.context->ClearRenderTargetView(target, clear);

        const UINT dpi = surface.window ? GetDpiForWindow(surface.window) : 96;
        const float scale = dpi ? static_cast<float>(dpi) / 96.0f : 1.0f;
        double fade = std::clamp((nowMs - surface.fadeStart) / kFadeInMs, 0.0, 1.0);
        fade = fade * fade * (3.0 - 2.0 * fade);
        WeatherConstants constants{};
        constants.resolutionX = static_cast<float>(surface.width) / scale;
        constants.resolutionY = static_cast<float>(surface.height) / scale;
        constants.pixelX = 1.0f / scale;
        constants.pixelY = 1.0f / scale;
        constants.time = static_cast<float>(elapsedSeconds);
        constants.mode = settings.mode == lume::wallpaper::WeatherEffectMode::Rain ? 1.0f : 0.0f;
        constants.intensity = settings.intensity;
        constants.speed = settings.speed;
        constants.wind = settings.wind;
        constants.opacity = static_cast<float>(fade);

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(graphics.context->Map(graphics.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD,
                                         0, &mapped))) return false;
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        graphics.context->Unmap(graphics.constants.Get(), 0);

        graphics.context->IASetInputLayout(nullptr);
        graphics.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        graphics.context->VSSetShader(graphics.vertexShader.Get(), nullptr, 0);
        graphics.context->PSSetShader(graphics.pixelShader.Get(), nullptr, 0);
        ID3D11Buffer* buffer = graphics.constants.Get();
        graphics.context->PSSetConstantBuffers(0, 1, &buffer);
        graphics.context->Draw(3, 0);

        const HRESULT present = surface.chain->Present(0, 0);
        if (present == DXGI_ERROR_DEVICE_REMOVED || present == DXGI_ERROR_DEVICE_RESET ||
            (FAILED(present) && present != DXGI_STATUS_OCCLUDED)) {
            SetError(L"weather overlay: presenting failed");
            return false;
        }
        if (!IsWindowVisible(surface.window)) desktop_level::Place(surface.window, true, false);
        return true;
    }

    static void PumpMessages() {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    static void WaitForSignal(HANDLE stop, HANDLE wake, HANDLE timer, double delayMs) {
        delayMs = std::clamp(delayMs, 1.0, 2000.0);
        HANDLE handles[3]{};
        DWORD count = 0;
        handles[count++] = stop;
        if (wake) handles[count++] = wake;
        bool timerArmed = false;
        if (timer) {
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(delayMs * 10000.0);
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                handles[count++] = timer;
                timerArmed = true;
            }
        }
        WaitForMultipleObjects(count, handles, FALSE,
                               timerArmed ? INFINITE : static_cast<DWORD>(std::ceil(delayMs)));
    }

    void ThreadMain() {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool classReady = RegisterWindowClass(instance);
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);

        Graphics graphics;
        bool graphicsReady = false;
        std::vector<std::unique_ptr<Surface>> surfaces;
        std::vector<MonitorInfo> monitors;
        const double startMs = NowMilliseconds();
        double nextPolicyMs = 0;
        double nextMonitorMs = 0;
        double nextFrameMs = 0;
        std::uint64_t seenSettings = 0;
        auto settings = LoadSettings(seenSettings);

        while (!stopRequested.load(std::memory_order_acquire)) {
            PumpMessages();
            if (settingsVersion.load(std::memory_order_acquire) != seenSettings) {
                settings = LoadSettings(seenSettings);
                nextPolicyMs = 0;
            }
            const double now = NowMilliseconds();
            if (!classReady) {
                SetError(L"weather overlay: window class unavailable");
                WaitForSignal(stopEvent, wakeEvent, timer, 1000);
                continue;
            }
            const bool policyDue = settings.mode == lume::wallpaper::WeatherEffectMode::Off ||
                                   now >= nextPolicyMs;
            std::vector<MonitorInfo> active;
            if (policyDue) {
                if (settings.mode != lume::wallpaper::WeatherEffectMode::Off) {
                    if (topologyDirty.exchange(false, std::memory_order_acq_rel) || now >= nextMonitorMs) {
                        std::vector<MonitorInfo> current;
                        if (EnumerateMonitors(current) &&
                            (monitors.empty() || !SameMonitors(monitors, current))) {
                            if (graphicsReady) DestroyAll(graphics, surfaces);
                            monitors = std::move(current);
                        }
                        nextMonitorMs = now + kMonitorPollMs;
                    }
                    ComputeActiveMonitors(monitors, active);
                }
                // Release the whole device, compiled shaders and swapchains while
                // the desktop is fully covered by a fullscreen application, and
                // rebuild them after the desktop becomes visible again.
                if (settings.mode == lume::wallpaper::WeatherEffectMode::Off || active.empty()) {
                    if (graphicsReady) {
                        DestroyAll(graphics, surfaces);
                        graphics = {};
                        graphicsReady = false;
                    }
                } else {
                    if (!graphicsReady) {
                        std::wstring problem;
                        if (!InitializeGraphics(graphics, problem)) {
                            SetError(std::move(problem));
                            WaitForSignal(stopEvent, wakeEvent, timer, 3000);
                            continue;
                        }
                        SetError({});
                        graphicsReady = true;
                    }
                    UpdateSurfaces(graphics, surfaces, active);
                }
                nextPolicyMs = now + kPolicyIntervalMs;
            }

            bool failed = false;
            if (!surfaces.empty()) {
                const double elapsed = (NowMilliseconds() - startMs) / 1000.0;
                for (auto& surface : surfaces) {
                    if (!Draw(graphics, *surface, NowMilliseconds(), settings, elapsed)) {
                        failed = true;
                        break;
                    }
                }
            }
            if (failed) {
                DestroyAll(graphics, surfaces);
                graphics = {};
                graphicsReady = false;
                nextPolicyMs = 0;
                WaitForSignal(stopEvent, wakeEvent, timer, 800);
                continue;
            }

            if (!surfaces.empty()) {
                const double frameNow = NowMilliseconds();
                nextFrameMs = frameNow + kFrameIntervalMs;
                nextPolicyMs = std::max(nextPolicyMs, nextFrameMs);
            } else {
                nextFrameMs = NowMilliseconds() + kPolicyIntervalMs;
            }
            const double target = std::min(nextFrameMs, nextPolicyMs);
            WaitForSignal(stopEvent, wakeEvent, timer, target - NowMilliseconds());
        }

        DestroyAll(graphics, surfaces);
        graphics = {};
        if (timer) CloseHandle(timer);
        if (SUCCEEDED(comResult)) CoUninitialize();
    }

    bool Start(const lume::wallpaper::WeatherEffectSettings& settings) {
        if (running.load()) {
            Update(settings);
            return true;
        }
        stopRequested.store(false);
        {
            std::lock_guard<std::mutex> lock(settingsMutex);
            pendingSettings = lume::wallpaper::NormalizeWeatherEffectSettings(settings);
            settingsVersion.fetch_add(1, std::memory_order_release);
        }
        stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!stopEvent || !wakeEvent) {
            if (stopEvent) CloseHandle(stopEvent);
            if (wakeEvent) CloseHandle(wakeEvent);
            stopEvent = wakeEvent = nullptr;
            SetError(L"weather overlay: event creation failed");
            return false;
        }
        running.store(true);
        try {
            worker = std::thread([this] { ThreadMain(); });
        } catch (...) {
            running.store(false);
            CloseHandle(stopEvent);
            CloseHandle(wakeEvent);
            stopEvent = wakeEvent = nullptr;
            SetError(L"weather overlay: worker thread creation failed");
            return false;
        }
        return true;
    }

    void Update(const lume::wallpaper::WeatherEffectSettings& settings) {
        std::lock_guard<std::mutex> lock(settingsMutex);
        pendingSettings = lume::wallpaper::NormalizeWeatherEffectSettings(settings);
        settingsVersion.fetch_add(1, std::memory_order_release);
        if (wakeEvent) SetEvent(wakeEvent);
    }

    void Stop() {
        if (!worker.joinable()) {
            running.store(false);
            return;
        }
        stopRequested.store(true, std::memory_order_release);
        if (stopEvent) SetEvent(stopEvent);
        worker.join();
        if (stopEvent) CloseHandle(stopEvent);
        if (wakeEvent) CloseHandle(wakeEvent);
        stopEvent = wakeEvent = nullptr;
        running.store(false);
    }
};

WeatherEffectOverlay::WeatherEffectOverlay() : impl_(std::make_unique<Impl>()) {}
WeatherEffectOverlay::~WeatherEffectOverlay() { impl_->Stop(); }

bool WeatherEffectOverlay::Start(const lume::wallpaper::WeatherEffectSettings& settings) {
    return impl_->Start(settings);
}

void WeatherEffectOverlay::Update(const lume::wallpaper::WeatherEffectSettings& settings) {
    impl_->Update(settings);
}

void WeatherEffectOverlay::Stop() { impl_->Stop(); }

bool WeatherEffectOverlay::Running() const {
    return impl_->running.load(std::memory_order_acquire);
}

std::wstring WeatherEffectOverlay::LastError() const {
    std::lock_guard<std::mutex> lock(impl_->errorMutex);
    return impl_->error;
}

}  // namespace lume::platform::windows::wallpaper
