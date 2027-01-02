#include "platform/windows/wallpaper/ffmpeg_video_player.h"
#include "platform/windows/wallpaper/static_image.h"
#include "platform/windows/wallpaper/wallpaper_pipe.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <errno.h>
#include <limits>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixfmt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace lume::platform::windows::wallpaper {
namespace {

enum class FfmpegLibrary : int {
    avutil = 0,
    swresample,
    swscale,
    avcodec,
    avformat,
    count
};

constexpr const wchar_t* kFfmpegLibraryNames[] = {
    L"avutil-61.dll", L"swresample-7.dll", L"swscale-10.dll", L"avcodec-63.dll", L"avformat-63.dll"
};

// FFmpeg's Windows headers do not mark functions dllimport, so its import
// libraries emit data imports that /DELAYLOAD cannot defer. Bind the small set
// of entry points we use explicitly and keep the DLLs out of the process until
// a video wallpaper actually needs them.
#define LUME_FFMPEG_FUNCTION_LIST(X) \
    X(av_buffer_ref, avutil) \
    X(av_buffer_unref, avutil) \
    X(av_dict_free, avutil) \
    X(av_dict_set, avutil) \
    X(av_frame_alloc, avutil) \
    X(av_frame_free, avutil) \
    X(av_free, avutil) \
    X(av_freep, avutil) \
    X(av_hwdevice_ctx_alloc, avutil) \
    X(av_hwdevice_ctx_init, avutil) \
    X(av_log_set_level, avutil) \
    X(av_malloc, avutil) \
    X(av_strerror, avutil) \
    X(avutil_version, avutil) \
    X(swresample_version, swresample) \
    X(sws_freeContext, swscale) \
    X(sws_getContext, swscale) \
    X(sws_scale, swscale) \
    X(swscale_version, swscale) \
    X(av_packet_alloc, avcodec) \
    X(av_packet_free, avcodec) \
    X(av_packet_unref, avcodec) \
    X(avcodec_alloc_context3, avcodec) \
    X(avcodec_flush_buffers, avcodec) \
    X(avcodec_free_context, avcodec) \
    X(avcodec_open2, avcodec) \
    X(avcodec_parameters_to_context, avcodec) \
    X(avcodec_receive_frame, avcodec) \
    X(avcodec_send_packet, avcodec) \
    X(avcodec_version, avcodec) \
    X(av_find_best_stream, avformat) \
    X(av_guess_frame_rate, avformat) \
    X(av_read_frame, avformat) \
    X(av_seek_frame, avformat) \
    X(avformat_alloc_context, avformat) \
    X(avformat_close_input, avformat) \
    X(avformat_find_stream_info, avformat) \
    X(avformat_open_input, avformat) \
    X(avformat_seek_file, avformat) \
    X(avformat_version, avformat) \
    X(avio_alloc_context, avformat) \
    X(avio_context_free, avformat)

struct FfmpegApi {
    HMODULE modules[static_cast<int>(FfmpegLibrary::count)]{};
#define LUME_FFMPEG_DECLARE_FIELD(name, library) decltype(&::name) name = nullptr;
    LUME_FFMPEG_FUNCTION_LIST(LUME_FFMPEG_DECLARE_FIELD)
#undef LUME_FFMPEG_DECLARE_FIELD
};

FfmpegApi& RuntimeApi() {
    static FfmpegApi api;
    return api;
}

void ReleaseFfmpegModules(FfmpegApi& api) {
    // Parents before dependencies so every import edge is released.
    constexpr int kUnloadOrder[] = {
        static_cast<int>(FfmpegLibrary::avformat),
        static_cast<int>(FfmpegLibrary::avcodec),
        static_cast<int>(FfmpegLibrary::swscale),
        static_cast<int>(FfmpegLibrary::swresample),
        static_cast<int>(FfmpegLibrary::avutil),
    };
    for (const int index : kUnloadOrder) {
        if (api.modules[index]) {
            FreeLibrary(api.modules[index]);
            api.modules[index] = nullptr;
        }
    }
#define LUME_FFMPEG_CLEAR_FIELD(name, library) api.name = nullptr;
    LUME_FFMPEG_FUNCTION_LIST(LUME_FFMPEG_CLEAR_FIELD)
#undef LUME_FFMPEG_CLEAR_FIELD
}

std::wstring RuntimeDirectory() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) return {};
        if (length < path.size()) {
            path.resize(length);
            break;
        }
        path.resize(path.size() * 2);
    }
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    return path.substr(0, slash + 1);
}

}  // namespace

bool FfmpegRuntimeLoaded() {
    for (const auto* name : kFfmpegLibraryNames) {
        if (GetModuleHandleW(name)) return true;
    }
    return false;
}

bool LoadFfmpegRuntime() {
    FfmpegApi& api = RuntimeApi();
    if (api.modules[static_cast<int>(FfmpegLibrary::avutil)]) return true;
    const std::wstring directory = RuntimeDirectory();
    if (directory.empty()) return false;
    for (int index = 0; index < static_cast<int>(FfmpegLibrary::count); ++index) {
        const std::wstring path = directory + kFfmpegLibraryNames[index];
        api.modules[index] = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!api.modules[index]) {
            ReleaseFfmpegModules(api);
            return false;
        }
    }
    bool ok = true;
#define LUME_FFMPEG_RESOLVE_FIELD(name, library) \
    api.name = reinterpret_cast<decltype(&::name)>(GetProcAddress( \
        api.modules[static_cast<int>(FfmpegLibrary::library)], #name)); \
    if (!api.name) ok = false;
    LUME_FFMPEG_FUNCTION_LIST(LUME_FFMPEG_RESOLVE_FIELD)
#undef LUME_FFMPEG_RESOLVE_FIELD
    if (ok) {
        ok = api.avutil_version() > 0 && api.avcodec_version() > 0 &&
            api.avformat_version() > 0 && api.swscale_version() > 0 &&
            api.swresample_version() > 0;
    }
    if (!ok) {
        ReleaseFfmpegModules(api);
        return false;
    }
    return true;
}

bool UnloadFfmpegRuntime() {
    ReleaseFfmpegModules(RuntimeApi());
    return !FfmpegRuntimeLoaded();
}

#undef LUME_FFMPEG_FUNCTION_LIST
#define av_buffer_ref RuntimeApi().av_buffer_ref
#define av_buffer_unref RuntimeApi().av_buffer_unref
#define av_dict_free RuntimeApi().av_dict_free
#define av_dict_set RuntimeApi().av_dict_set
#define av_frame_alloc RuntimeApi().av_frame_alloc
#define av_frame_free RuntimeApi().av_frame_free
#define av_free RuntimeApi().av_free
#define av_freep RuntimeApi().av_freep
#define av_hwdevice_ctx_alloc RuntimeApi().av_hwdevice_ctx_alloc
#define av_hwdevice_ctx_init RuntimeApi().av_hwdevice_ctx_init
#define av_log_set_level RuntimeApi().av_log_set_level
#define av_malloc RuntimeApi().av_malloc
#define av_strerror RuntimeApi().av_strerror
#define avutil_version RuntimeApi().avutil_version
#define swresample_version RuntimeApi().swresample_version
#define sws_freeContext RuntimeApi().sws_freeContext
#define sws_getContext RuntimeApi().sws_getContext
#define sws_scale RuntimeApi().sws_scale
#define swscale_version RuntimeApi().swscale_version
#define av_packet_alloc RuntimeApi().av_packet_alloc
#define av_packet_free RuntimeApi().av_packet_free
#define av_packet_unref RuntimeApi().av_packet_unref
#define avcodec_alloc_context3 RuntimeApi().avcodec_alloc_context3
#define avcodec_flush_buffers RuntimeApi().avcodec_flush_buffers
#define avcodec_free_context RuntimeApi().avcodec_free_context
#define avcodec_open2 RuntimeApi().avcodec_open2
#define avcodec_parameters_to_context RuntimeApi().avcodec_parameters_to_context
#define avcodec_receive_frame RuntimeApi().avcodec_receive_frame
#define avcodec_send_packet RuntimeApi().avcodec_send_packet
#define avcodec_version RuntimeApi().avcodec_version
#define av_find_best_stream RuntimeApi().av_find_best_stream
#define av_guess_frame_rate RuntimeApi().av_guess_frame_rate
#define av_read_frame RuntimeApi().av_read_frame
#define av_seek_frame RuntimeApi().av_seek_frame
#define avformat_alloc_context RuntimeApi().avformat_alloc_context
#define avformat_close_input RuntimeApi().avformat_close_input
#define avformat_find_stream_info RuntimeApi().avformat_find_stream_info
#define avformat_open_input RuntimeApi().avformat_open_input
#define avformat_seek_file RuntimeApi().avformat_seek_file
#define avformat_version RuntimeApi().avformat_version
#define avio_alloc_context RuntimeApi().avio_alloc_context
#define avio_context_free RuntimeApi().avio_context_free

namespace {

using Microsoft::WRL::ComPtr;

struct PipeSource {
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::uint64_t size = 0;
    std::uint64_t position = 0;
    ~PipeSource() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};

bool Exchange(HANDLE handle, bool write, void* data, DWORD size) {
    auto* bytes = static_cast<char*>(data);
    while (size) {
        DWORD done = 0;
        const BOOL ok = write ? WriteFile(handle, bytes, size, &done, nullptr)
                              : ReadFile(handle, bytes, size, &done, nullptr);
        if (!ok || !done) return false;
        bytes += done;
        size -= done;
    }
    return true;
}

int PipeRead(void* opaque, std::uint8_t* buffer, int count) {
    auto& s = *static_cast<PipeSource*>(opaque);
    if (count <= 0) return 0;
    if (s.position >= s.size) return AVERROR_EOF;
    const std::uint64_t remaining = s.size - s.position;
    const std::uint64_t wanted = std::min<std::uint64_t>(
        std::min<std::uint64_t>(static_cast<std::uint64_t>(count), remaining),
        wallpaper_pipe::MaxRead);
    if (!wanted) return AVERROR_EOF;
    wallpaper_pipe::Request request{s.position, static_cast<std::uint32_t>(wanted)};
    std::uint32_t got = 0;
    if (!Exchange(s.handle, true, &request, sizeof(request)) ||
        !Exchange(s.handle, false, &got, 4) || got > request.length ||
        (got && !Exchange(s.handle, false, buffer, got))) {
        return AVERROR(EIO);
    }
    s.position += got;
    return static_cast<int>(got);
}

std::int64_t PipeSeek(void* opaque, std::int64_t offset, int whence) {
    auto& s = *static_cast<PipeSource*>(opaque);
    if (whence == AVSEEK_SIZE) return static_cast<std::int64_t>(s.size);
    whence &= ~AVSEEK_FORCE;
    std::int64_t base = 0;
    if (whence == SEEK_SET) base = 0;
    else if (whence == SEEK_CUR) base = static_cast<std::int64_t>(s.position);
    else if (whence == SEEK_END) base = static_cast<std::int64_t>(s.size);
    else return AVERROR(EINVAL);
    const std::int64_t next = base + offset;
    if (next < 0 || static_cast<std::uint64_t>(next) > s.size) return AVERROR(EINVAL);
    s.position = static_cast<std::uint64_t>(next);
    return next;
}

// Converts a loopback media-server URL ("http://127.0.0.1:<port>/<path>")
// into a pipe-backed AVIOContext. Returns nullptr for ordinary local paths.
AVIOContext* OpenPipeIo(const std::string& url, std::string& error) {
    const std::string uri = wallpaper_pipe::PlayerUrl(url);
    if (uri.empty()) return nullptr;
    constexpr char prefix[] = "lume://";
    const auto slash = uri.find('/', sizeof(prefix) - 1);
    if (slash == std::string::npos || slash == sizeof(prefix) - 1 ||
        slash - (sizeof(prefix) - 1) > 5) {
        error = "MEDIA_PIPE_URL";
        return nullptr;
    }
    unsigned port = 0;
    for (auto i = sizeof(prefix) - 1; i < slash; ++i) {
        if (uri[i] < '0' || uri[i] > '9') {
            error = "MEDIA_PIPE_URL";
            return nullptr;
        }
        port = port * 10 + static_cast<unsigned>(uri[i] - '0');
    }
    const auto path = uri.substr(slash);
    if (!port || port > 65535 || path.size() > wallpaper_pipe::MaxPath) {
        error = "MEDIA_PIPE_URL";
        return nullptr;
    }
    const auto name = wallpaper_pipe::Name(port);
    HANDLE handle = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 50 && handle == INVALID_HANDLE_VALUE; ++attempt) {
        handle = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
            OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_PIPE_BUSY) break;
            WaitNamedPipeW(name.c_str(), 100);
        }
    }
    if (handle == INVALID_HANDLE_VALUE) {
        error = "MEDIA_PIPE_OPEN";
        return nullptr;
    }
    auto* source = new PipeSource;
    source->handle = handle;
    std::uint32_t length = static_cast<std::uint32_t>(path.size());
    if (!Exchange(handle, true, const_cast<char*>(wallpaper_pipe::Magic), 4) ||
        !Exchange(handle, true, &length, 4) ||
        !Exchange(handle, true, const_cast<char*>(path.data()), length) ||
        !Exchange(handle, false, &source->size, 8) || !source->size) {
        delete source;
        error = "MEDIA_PIPE_LOAD";
        return nullptr;
    }
    auto* buffer = static_cast<unsigned char*>(av_malloc(64 * 1024));
    if (!buffer) {
        delete source;
        error = "MEDIA_OUT_OF_MEMORY";
        return nullptr;
    }
    AVIOContext* io = avio_alloc_context(buffer, 64 * 1024, 0, source, &PipeRead, nullptr, &PipeSeek);
    if (!io) {
        av_free(buffer);
        delete source;
        error = "MEDIA_OUT_OF_MEMORY";
        return nullptr;
    }
    return io;
}

std::string AvErrorText(int code) {
    char text[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(code, text, sizeof(text));
    return text;
}

const char* kShaderSource = R"HLSL(
cbuffer Params : register(b0) {
    float2 uvScale;
    float2 uvOffset;
    float4 coeffs; // cr->R, cb->G, cr->G, cb->B
    float2 uvMax;
    float2 rangeY;
    float2 rangeUV;
    float bitScale;
    float3 pad;
};
Texture2D<float> texY : register(t0);
Texture2D<float2> texUV : register(t1);
SamplerState linearClamp : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    float2 p = float2((id == 1) ? 2.0 : 0.0, (id == 2) ? 2.0 : 0.0);
    VSOut o;
    o.uv = p;
    o.pos = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
    return o;
}

float4 PSMain(VSOut input) : SV_Target {
    float2 uv = input.uv * uvScale + uvOffset;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
        return float4(0.0, 0.0, 0.0, 1.0);
    float2 tuv = uv * uvMax;
    float y = texY.Sample(linearClamp, tuv) * bitScale;
    float2 chroma = texUV.Sample(linearClamp, tuv) * bitScale;
    y = (y - rangeY.x) * rangeY.y;
    float cb = (chroma.x - rangeUV.x) * rangeUV.y;
    float cr = (chroma.y - rangeUV.x) * rangeUV.y;
    float r = y + coeffs.x * cr;
    float g = y + coeffs.y * cb + coeffs.z * cr;
    float b = y + coeffs.w * cb;
    return float4(saturate(float3(r, g, b)), 1.0);
}
)HLSL";

struct ShaderParams {
    float uvScale[2] = {1.0f, 1.0f};
    float uvOffset[2] = {0.0f, 0.0f};
    float coeffs[4] = {1.5748f, -0.187324f, -0.468124f, 1.8556f};
    float uvMax[2] = {1.0f, 1.0f};
    float rangeY[2] = {16.0f / 255.0f, 255.0f / 219.0f};
    float rangeUV[2] = {128.0f / 255.0f, 255.0f / 224.0f};
    float bitScale = 1.0f;
    float pad[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
};

struct FrameInfo {
    unsigned width = 0;
    unsigned height = 0;
    bool fullRange = false;
    bool bt601 = false;
};

std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), result.data(), length, nullptr, nullptr);
    return result;
}

AVPixelFormat SelectPixelFormat(AVCodecContext*, const AVPixelFormat* formats) {
    for (const AVPixelFormat* p = formats; p && *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_D3D11) return *p;
    }
    return formats ? formats[0] : AV_PIX_FMT_NONE;
}

}  // namespace

struct FfmpegVideoPlayer::Impl {
    HWND host = nullptr;
    std::string media;
    int initialWidth = 0, initialHeight = 0;
    bool initialCover = true;
    bool initialPaused = false;

    std::thread worker;
    std::vector<std::uint8_t> yPlane, uvPlane;
    HANDLE readyEvent = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> readyOk{false};
    std::atomic<bool> stop{false};
    std::atomic<bool> running{false};
    std::atomic<bool> paused{false};
    std::atomic<bool> failed{false};
    std::atomic<std::uint64_t> presentedFrames{0};
    std::atomic<std::uint64_t> lastPresentTick{0};

    std::mutex mutex;
    std::condition_variable cv;
    std::string failedError;
    bool cover = true;
    int pendingWidth = 0, pendingHeight = 0;
    std::uint64_t coverGeneration = 0;
    std::uint64_t resizeGeneration = 0;
    bool saveRequested = false;
    bool saveDone = false;
    bool saveResult = false;
    std::wstring savePath;

    // Worker-thread-only state.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> swapchain;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Texture2D> backbuffer;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cbuffer;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Texture2D> hwTarget;
    ComPtr<ID3D11Texture2D> swY, swUV;
    ComPtr<ID3D11ShaderResourceView> yView, uvView;
    DXGI_FORMAT targetFormat = DXGI_FORMAT_UNKNOWN;
    unsigned textureWidth = 0, textureHeight = 0;
    int swapWidth = 0, swapHeight = 0;
    bool swapFlip = true;
    bool hwDecode = false;
    bool currentHwTextures = false;
    std::uint64_t appliedCoverGeneration = 0;
    std::uint64_t appliedResizeGeneration = 0;
    bool hasFrame = false;
    FrameInfo frameInfo;

    AVFormatContext* format = nullptr;
    AVCodecContext* codec = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    AVIOContext* avio = nullptr;
    AVBufferRef* hwDevice = nullptr;
    SwsContext* sws = nullptr;
    int videoStream = -1;
    double fps = 30.0;
    bool eofInput = false;
    double fallbackPts = 0.0;
    double lastPts = 0.0;
    bool clockStarted = false;
    double basePts = 0.0;
    std::chrono::steady_clock::time_point baseWall;
    bool readySignaled = false;

    std::string ErrorText() {
        std::lock_guard<std::mutex> lock(mutex);
        return failedError;
    }

    void Fail(const std::string& message) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (failedError.empty()) failedError = message;
        }
        failed = true;
        running = false;
        if (readyEvent) SetEvent(readyEvent);
        cv.notify_all();
    }

    bool CreateDevice() {
        UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 2,
            D3D11_SDK_VERSION, &device, nullptr, &context);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels + 1, 1,
                D3D11_SDK_VERSION, &device, nullptr, &context);
        }
        if (FAILED(hr)) {
            Fail("VIDEO_D3D11_DEVICE");
            return false;
        }
        return true;
    }

    int WindowWidth() const {
        if (initialWidth > 0) return initialWidth;
        RECT rect{};
        if (host && GetClientRect(host, &rect)) return std::max<int>(1, rect.right - rect.left);
        return 16;
    }
    int WindowHeight() const {
        if (initialHeight > 0) return initialHeight;
        RECT rect{};
        if (host && GetClientRect(host, &rect)) return std::max<int>(1, rect.bottom - rect.top);
        return 9;
    }

    bool CreateSwapchain(int width, int height) {
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
            Fail("VIDEO_DXGI_FACTORY");
            return false;
        }
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
        HRESULT hr = factory->CreateSwapChainForHwnd(device.Get(), host, &desc, nullptr, nullptr, &swapchain);
        swapFlip = true;
        if (FAILED(hr)) {
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            hr = factory->CreateSwapChainForHwnd(device.Get(), host, &desc, nullptr, nullptr, &swapchain);
        }
        if (FAILED(hr)) {
            swapFlip = false;
            DXGI_SWAP_CHAIN_DESC legacy{};
            legacy.BufferDesc.Width = static_cast<UINT>(width);
            legacy.BufferDesc.Height = static_cast<UINT>(height);
            legacy.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            legacy.SampleDesc.Count = 1;
            legacy.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            legacy.BufferCount = 1;
            legacy.OutputWindow = host;
            legacy.Windowed = TRUE;
            legacy.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            ComPtr<IDXGISwapChain> legacyChain;
            hr = factory->CreateSwapChain(device.Get(), &legacy, &legacyChain);
            if (SUCCEEDED(hr)) hr = legacyChain.As(&swapchain);
        }
        if (FAILED(hr)) {
            Fail("VIDEO_SWAPCHAIN");
            return false;
        }
        swapWidth = width;
        swapHeight = height;
        return CreateRenderTarget();
    }

    bool CreateRenderTarget() {
        rtv.Reset();
        backbuffer.Reset();
        if (FAILED(swapchain->GetBuffer(0, IID_PPV_ARGS(&backbuffer)))) {
            Fail("VIDEO_SWAPCHAIN_BUFFER");
            return false;
        }
        if (SUCCEEDED(device->CreateRenderTargetView(backbuffer.Get(), nullptr, &rtv))) return true;
        Fail("VIDEO_RENDER_TARGET");
        return false;
    }

    bool CreateShaders() {
        ComPtr<ID3DBlob> vsBlob, psBlob, errors;
        HRESULT hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), "ffmpeg_video_player.hlsl",
            nullptr, nullptr, "VSMain", "vs_5_0",
            D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS, 0, &vsBlob, &errors);
        if (FAILED(hr)) {
            Fail("VIDEO_SHADER_VS " + (errors ? std::string(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()) : std::string()));
            return false;
        }
        hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), "ffmpeg_video_player.hlsl",
            nullptr, nullptr, "PSMain", "ps_5_0",
            D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS, 0, &psBlob, &errors);
        if (FAILED(hr)) {
            Fail("VIDEO_SHADER_PS " + (errors ? std::string(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()) : std::string()));
            return false;
        }
        if (FAILED(device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs)) ||
            FAILED(device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps))) {
            Fail("VIDEO_SHADER_CREATE");
            return false;
        }
        D3D11_BUFFER_DESC bufferDesc{};
        bufferDesc.ByteWidth = sizeof(ShaderParams);
        bufferDesc.Usage = D3D11_USAGE_DYNAMIC;
        bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&bufferDesc, nullptr, &cbuffer))) {
            Fail("VIDEO_CONSTANT_BUFFER");
            return false;
        }
        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&samplerDesc, &sampler))) {
            Fail("VIDEO_SAMPLER");
            return false;
        }
        return true;
    }

    void DestroyDecoder() {
        if (codec) avcodec_free_context(&codec);
        if (format) avformat_close_input(&format);
        if (avio) {
            if (avio->buffer) av_freep(&avio->buffer);
            avio_context_free(&avio);
        }
        if (hwDevice) av_buffer_unref(&hwDevice);
        if (packet) av_packet_free(&packet);
        if (frame) av_frame_free(&frame);
        if (sws) {
            sws_freeContext(sws);
            sws = nullptr;
        }
        videoStream = -1;
        eofInput = false;
        fallbackPts = 0.0;
        lastPts = 0.0;
        clockStarted = false;
    }

    bool OpenDecoder() {
        av_log_set_level(AV_LOG_ERROR);
        std::string pipeError;
        AVDictionary* options = nullptr;
        av_dict_set(&options, "protocol_whitelist", "file", 0);
        int result = 0;
        if (media.compare(0, 17, "http://127.0.0.1:") == 0 || !wallpaper_pipe::PlayerUrl(media).empty()) {
            avio = OpenPipeIo(media, pipeError);
            if (!avio) {
                av_dict_free(&options);
                Fail(pipeError.empty() ? "MEDIA_OPEN" : pipeError);
                return false;
            }
            format = avformat_alloc_context();
            if (!format) {
                av_dict_free(&options);
                Fail("MEDIA_OUT_OF_MEMORY");
                return false;
            }
            format->pb = avio;
            format->flags |= AVFMT_FLAG_CUSTOM_IO;
            result = avformat_open_input(&format, nullptr, nullptr, &options);
        } else {
            result = avformat_open_input(&format, media.c_str(), nullptr, &options);
        }
        av_dict_free(&options);
        if (result < 0) {
            Fail("MEDIA_OPEN " + AvErrorText(result));
            return false;
        }
        result = avformat_find_stream_info(format, nullptr);
        if (result < 0) {
            Fail("MEDIA_STREAM_INFO " + AvErrorText(result));
            return false;
        }
        const AVCodec* decoder = nullptr;
        videoStream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (videoStream < 0 || !decoder) {
            Fail("MEDIA_NO_VIDEO");
            return false;
        }
        AVStream* stream = format->streams[videoStream];
        const AVRational rate = av_guess_frame_rate(format, stream, nullptr);
        if (rate.num > 0 && rate.den > 0) {
            const double guessed = av_q2d(rate);
            if (guessed > 1.0 && guessed < 240.0) fps = guessed;
        }
        auto openCodec = [&](bool useHardware) -> int {
            codec = avcodec_alloc_context3(decoder);
            if (!codec) return AVERROR(ENOMEM);
            int r = avcodec_parameters_to_context(codec, stream->codecpar);
            if (r < 0) return r;
            codec->pkt_timebase = stream->time_base;
            if (useHardware) {
                if (hwDevice || CreateHwDevice()) {
                    codec->hw_device_ctx = av_buffer_ref(hwDevice);
                    codec->get_format = &SelectPixelFormat;
                }
            }
            r = avcodec_open2(codec, decoder, nullptr);
            if (r < 0) {
                avcodec_free_context(&codec);
                return r;
            }
            hwDecode = useHardware && codec->hw_device_ctx != nullptr;
            return 0;
        };
        result = openCodec(true);
        if (result < 0) hwDecode = false;
        if (!codec) result = openCodec(false);
        if (result < 0 || !codec) {
            Fail("MEDIA_CODEC_OPEN " + AvErrorText(result));
            return false;
        }
        packet = av_packet_alloc();
        frame = av_frame_alloc();
        if (!packet || !frame) {
            Fail("MEDIA_OUT_OF_MEMORY");
            return false;
        }
        return true;
    }

    bool CreateHwDevice() {
        hwDevice = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
        if (!hwDevice) return false;
        auto* deviceContext = reinterpret_cast<AVHWDeviceContext*>(hwDevice->data);
        auto* d3d = reinterpret_cast<AVD3D11VADeviceContext*>(deviceContext->hwctx);
        d3d->device = device.Get();
        if (d3d->device) d3d->device->AddRef();
        d3d->device_context = context.Get();
        if (d3d->device_context) d3d->device_context->AddRef();
        if (av_hwdevice_ctx_init(hwDevice) < 0) {
            av_buffer_unref(&hwDevice);
            return false;
        }
        return true;
    }

    bool SeekToStart() {
        if (!format || videoStream < 0) return false;
        const int result = av_seek_frame(format, videoStream, 0, AVSEEK_FLAG_BACKWARD);
        if (result < 0) {
            const int alt = avformat_seek_file(format, videoStream, std::numeric_limits<std::int64_t>::min(),
                format->start_time != AV_NOPTS_VALUE ? format->start_time : 0,
                format->start_time != AV_NOPTS_VALUE ? format->start_time : 0, 0);
            if (alt < 0) return false;
        }
        avcodec_flush_buffers(codec);
        eofInput = false;
        clockStarted = false;
        return true;
    }

    // Returns 1 for a decoded frame, 0 at end of stream that cannot loop, -1 on failure.
    int DecodeNextFrame(AVFrame* output, std::string& error) {
        while (true) {
            const int got = avcodec_receive_frame(codec, output);
            if (got == 0) return 1;
            if (got == AVERROR_EOF) {
                if (!SeekToStart()) return 0;
                continue;
            }
            if (got != AVERROR(EAGAIN)) {
                error = "MEDIA_DECODE " + AvErrorText(got);
                return -1;
            }
            if (!eofInput) {
                int read = av_read_frame(format, packet);
                if (read < 0) {
                    if (read == AVERROR_EOF || read == AVERROR_EXIT) {
                        avcodec_send_packet(codec, nullptr);
                        eofInput = true;
                    } else {
                        error = "MEDIA_READ " + AvErrorText(read);
                        return -1;
                    }
                    continue;
                }
                if (packet->stream_index != videoStream) {
                    av_packet_unref(packet);
                    continue;
                }
                const int sent = avcodec_send_packet(codec, packet);
                av_packet_unref(packet);
                if (sent < 0 && sent != AVERROR(EAGAIN)) {
                    error = "MEDIA_SEND " + AvErrorText(sent);
                    return -1;
                }
                continue;
            }
            if (!SeekToStart()) return 0;
        }
    }

    bool EnsureHwTarget(const D3D11_TEXTURE2D_DESC& srcDesc) {
        if (targetFormat == srcDesc.Format && textureWidth == srcDesc.Width &&
            textureHeight == srcDesc.Height && currentHwTextures && hwTarget && yView && uvView) {
            return true;
        }
        hwTarget.Reset();
        swY.Reset();
        swUV.Reset();
        yView.Reset();
        uvView.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = srcDesc.Width;
        desc.Height = srcDesc.Height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = srcDesc.Format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &hwTarget))) {
            Fail("VIDEO_TARGET_TEXTURE");
            return false;
        }
        const bool tenBit = srcDesc.Format == DXGI_FORMAT_P010;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MostDetailedMip = 0;
        view.Texture2D.MipLevels = 1;
        view.Format = tenBit ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
        if (FAILED(device->CreateShaderResourceView(hwTarget.Get(), &view, &yView))) {
            Fail("VIDEO_TARGET_SRV_Y");
            return false;
        }
        view.Format = tenBit ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
        if (FAILED(device->CreateShaderResourceView(hwTarget.Get(), &view, &uvView))) {
            Fail("VIDEO_TARGET_SRV_UV");
            return false;
        }
        targetFormat = srcDesc.Format;
        textureWidth = srcDesc.Width;
        textureHeight = srcDesc.Height;
        currentHwTextures = true;
        return true;
    }

    bool EnsureSwTargets(int width, int height) {
        if (!currentHwTextures && swY && swUV && yView && uvView &&
            textureWidth == static_cast<unsigned>(width) && textureHeight == static_cast<unsigned>(height)) {
            return true;
        }
        swY.Reset();
        swUV.Reset();
        hwTarget.Reset();
        yView.Reset();
        uvView.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &swY))) {
            Fail("VIDEO_SW_TEXTURE_Y");
            return false;
        }
        desc.Width = static_cast<UINT>(std::max(1, width / 2));
        desc.Height = static_cast<UINT>(std::max(1, height / 2));
        desc.Format = DXGI_FORMAT_R8G8_UNORM;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &swUV))) {
            Fail("VIDEO_SW_TEXTURE_UV");
            return false;
        }
        if (FAILED(device->CreateShaderResourceView(swY.Get(), nullptr, &yView)) ||
            FAILED(device->CreateShaderResourceView(swUV.Get(), nullptr, &uvView))) {
            Fail("VIDEO_SW_SRV");
            return false;
        }
        textureWidth = static_cast<unsigned>(width);
        textureHeight = static_cast<unsigned>(height);
        currentHwTextures = false;
        return true;
    }

    FrameInfo DeriveFrameInfo(const AVFrame* f) const {
        FrameInfo info;
        info.width = static_cast<unsigned>(f->width);
        info.height = static_cast<unsigned>(f->height);
        info.fullRange = f->color_range == AVCOL_RANGE_JPEG;
        const bool bt601Space = f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M;
        const bool bt709Space = f->colorspace == AVCOL_SPC_BT709;
        info.bt601 = bt601Space || (!bt709Space && info.height <= 576);
        return info;
    }

    bool UploadFrame(AVFrame* f) {
        frameInfo = DeriveFrameInfo(f);
        if (f->format == AV_PIX_FMT_D3D11) {
            auto* source = reinterpret_cast<ID3D11Texture2D*>(f->data[0]);
            const auto index = static_cast<UINT>(reinterpret_cast<std::intptr_t>(f->data[1]));
            if (!source) {
                Fail("VIDEO_HW_FRAME");
                return false;
            }
            D3D11_TEXTURE2D_DESC sourceDesc{};
            source->GetDesc(&sourceDesc);
            if (sourceDesc.Format != DXGI_FORMAT_NV12 && sourceDesc.Format != DXGI_FORMAT_P010) {
                Fail("VIDEO_HW_FORMAT");
                return false;
            }
            if (!EnsureHwTarget(sourceDesc)) return false;
            const UINT sourceSubresource = D3D11CalcSubresource(0, index, sourceDesc.MipLevels ? sourceDesc.MipLevels : 1);
            context->CopySubresourceRegion(hwTarget.Get(), 0, 0, 0, 0, source, sourceSubresource, nullptr);
            return true;
        }
        const int width = f->width, height = f->height;
        if (width <= 0 || height <= 0) {
            Fail("VIDEO_SW_FRAME");
            return false;
        }
        if (!EnsureSwTargets(width, height)) return false;
        if (!sws) {
            sws = sws_getContext(width, height, static_cast<AVPixelFormat>(f->format),
                width, height, AV_PIX_FMT_NV12, SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!sws) {
                Fail("VIDEO_SWSCALE");
                return false;
            }
        }
        yPlane.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
        uvPlane.resize(static_cast<std::size_t>(std::max(1, width / 2)) * 2 * static_cast<std::size_t>(std::max(1, height / 2)));
        std::uint8_t* dst[4] = {yPlane.data(), uvPlane.data(), nullptr, nullptr};
        const int dstStride[4] = {width, width, 0, 0};
        const int rows = sws_scale(sws, f->data, f->linesize, 0, height, dst, dstStride);
        if (rows <= 0) {
            Fail("VIDEO_SWSCALE_FRAME");
            return false;
        }
        const UINT uvWidth = static_cast<UINT>(std::max(1, width / 2));
        context->UpdateSubresource(swY.Get(), 0, nullptr, yPlane.data(), static_cast<UINT>(width), 0);
        context->UpdateSubresource(swUV.Get(), 0, nullptr, uvPlane.data(), uvWidth * 2, 0);
        return true;
    }

    // Resizes the swap chain if a newer size was requested. Worker thread only.
    bool ApplyResize() {
        std::uint64_t generation = 0;
        int width = 0, height = 0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            generation = resizeGeneration;
            width = pendingWidth;
            height = pendingHeight;
        }
        if (!generation || generation == appliedResizeGeneration || width <= 0 || height <= 0) return false;
        appliedResizeGeneration = generation;
        if (width == swapWidth && height == swapHeight) return false;
        if (!swapchain) return false;
        context->OMSetRenderTargets(0, nullptr, nullptr);
        rtv.Reset();
        backbuffer.Reset();
        if (FAILED(swapchain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
            DXGI_FORMAT_UNKNOWN, 0))) {
            Fail("VIDEO_SWAPCHAIN_RESIZE");
            return false;
        }
        swapWidth = width;
        swapHeight = height;
        return CreateRenderTarget();
    }

    bool RenderCurrent() {
        if (!hasFrame || !rtv || !yView || !uvView || swapWidth <= 0 || swapHeight <= 0) return false;
        bool useCover = true;
        std::uint64_t coverGen = 0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            useCover = cover;
            coverGen = coverGeneration;
        }
        appliedCoverGeneration = coverGen;
        const double targetAspect = static_cast<double>(swapWidth) / static_cast<double>(swapHeight);
        const double sourceAspect = frameInfo.height ? static_cast<double>(frameInfo.width) / static_cast<double>(frameInfo.height) : targetAspect;
        float scaleU = 1.0f, scaleV = 1.0f;
        if (sourceAspect > 0.0 && targetAspect > 0.0) {
            const double ratioU = targetAspect / sourceAspect;
            if (useCover) {
                scaleU = static_cast<float>(std::min(1.0, ratioU));
                scaleV = static_cast<float>(std::min(1.0, 1.0 / ratioU));
            } else {
                scaleU = static_cast<float>(std::max(1.0, ratioU));
                scaleV = static_cast<float>(std::max(1.0, 1.0 / ratioU));
            }
        }
        ShaderParams params;
        params.uvScale[0] = scaleU;
        params.uvScale[1] = scaleV;
        params.uvOffset[0] = (1.0f - scaleU) * 0.5f;
        params.uvOffset[1] = (1.0f - scaleV) * 0.5f;
        const float uvMaxX = textureWidth ? static_cast<float>(frameInfo.width) / static_cast<float>(textureWidth) : 1.0f;
        const float uvMaxY = textureHeight ? static_cast<float>(frameInfo.height) / static_cast<float>(textureHeight) : 1.0f;
        params.uvMax[0] = std::min(1.0f, uvMaxX);
        params.uvMax[1] = std::min(1.0f, uvMaxY);
        if (frameInfo.fullRange) {
            params.rangeY[0] = 0.0f;
            params.rangeY[1] = 1.0f;
            params.rangeUV[0] = 0.5f;
            params.rangeUV[1] = 1.0f;
        } else {
            params.rangeY[0] = 16.0f / 255.0f;
            params.rangeY[1] = 255.0f / 219.0f;
            params.rangeUV[0] = 128.0f / 255.0f;
            params.rangeUV[1] = 255.0f / 224.0f;
        }
        if (frameInfo.bt601) {
            params.coeffs[0] = 1.402f;
            params.coeffs[1] = -0.344136f;
            params.coeffs[2] = -0.714136f;
            params.coeffs[3] = 1.772f;
        } else {
            params.coeffs[0] = 1.5748f;
            params.coeffs[1] = -0.187324f;
            params.coeffs[2] = -0.468124f;
            params.coeffs[3] = 1.8556f;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(cbuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            Fail("VIDEO_CONSTANT_MAP");
            return false;
        }
        std::memcpy(mapped.pData, &params, sizeof(params));
        context->Unmap(cbuffer.Get(), 0);
        D3D11_VIEWPORT viewport{};
        viewport.Width = static_cast<float>(swapWidth);
        viewport.Height = static_cast<float>(swapHeight);
        viewport.MaxDepth = 1.0f;
        ID3D11ShaderResourceView* views[2] = {yView.Get(), uvView.Get()};
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs.Get(), nullptr, 0);
        context->PSSetShader(ps.Get(), nullptr, 0);
        context->PSSetConstantBuffers(0, 1, cbuffer.GetAddressOf());
        context->PSSetSamplers(0, 1, sampler.GetAddressOf());
        context->PSSetShaderResources(0, 2, views);
        context->RSSetViewports(1, &viewport);
        context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        context->Draw(3, 0);
        ID3D11ShaderResourceView* nullViews[2] = {nullptr, nullptr};
        context->PSSetShaderResources(0, 2, nullViews);
        return true;
    }

    bool CaptureAndSaveFrame() {
        if (!backbuffer) return false;
        D3D11_TEXTURE2D_DESC desc{};
        backbuffer->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) return false;
        context->CopyResource(staging.Get(), backbuffer.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
        StaticImage image;
        image.width = desc.Width;
        image.height = desc.Height;
        image.canvasWidth = static_cast<int>(desc.Width);
        image.canvasHeight = static_cast<int>(desc.Height);
        image.sourceWidth = desc.Width;
        image.sourceHeight = desc.Height;
        image.pixels.resize(static_cast<std::size_t>(desc.Width) * static_cast<std::size_t>(desc.Height));
        for (UINT y = 0; y < desc.Height; ++y) {
            const auto* row = reinterpret_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch;
            for (UINT x = 0; x < desc.Width; ++x) {
                const std::uint8_t r = row[x * 4 + 0], g = row[x * 4 + 1], b = row[x * 4 + 2];
                image.pixels[static_cast<std::size_t>(y) * desc.Width + x] =
                    0xFF000000u | (static_cast<std::uint32_t>(r)) | (static_cast<std::uint32_t>(g) << 8) |
                    (static_cast<std::uint32_t>(b) << 16);
            }
        }
        context->Unmap(staging.Get(), 0);
        std::wstring path;
        {
            std::lock_guard<std::mutex> lock(mutex);
            path = savePath;
        }
        return SaveStaticImageJpeg(image, path);
    }

    void CompleteSave(bool result) {
        std::lock_guard<std::mutex> lock(mutex);
        saveRequested = false;
        saveDone = true;
        saveResult = result;
        cv.notify_all();
    }

    // Draws, saves if requested, and presents. Returns false on device failure.
    bool PresentCurrent(bool sync) {
        if (!RenderCurrent()) return false;
        bool save = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            save = saveRequested;
        }
        if (save) {
            const bool saved = CaptureAndSaveFrame();
            CompleteSave(saved);
        }
        const HRESULT present = swapchain->Present(sync ? 1 : 0, 0);
        if (present == DXGI_ERROR_DEVICE_REMOVED || present == DXGI_ERROR_DEVICE_RESET) {
            Fail("VIDEO_DEVICE_LOST");
            return false;
        }
        if (SUCCEEDED(present)) {
            presentedFrames.fetch_add(1, std::memory_order_relaxed);
            lastPresentTick.store(GetTickCount64(), std::memory_order_relaxed);
        }
        return true;
    }

    // Redraws while paused if a control changed the picture. Returns true if drawn.
    bool HandlePausedControls() {
        bool dirty = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            dirty = coverGeneration != appliedCoverGeneration || saveRequested ||
                (resizeGeneration != appliedResizeGeneration);
        }
        if (!dirty) return false;
        ApplyResize();
        if (!hasFrame) return false;
        return PresentCurrent(false);
    }

    void WaitUntilResumed() {
        while (!stop.load()) {
            HandlePausedControls();
            std::unique_lock<std::mutex> lock(mutex);
            cv.wait_for(lock, std::chrono::milliseconds(100), [&] {
                return stop.load() || !paused.load() || coverGeneration != appliedCoverGeneration ||
                    saveRequested || resizeGeneration != appliedResizeGeneration;
            });
            if (!paused.load()) break;
            lock.unlock();
            HandlePausedControls();
        }
        clockStarted = false;
    }

    // Waits until the frame's presentation timestamp is due. Returns false if stopping.
    bool WaitForDue(double pts) {
        if (!clockStarted || pts + 0.2 < lastPts || pts > lastPts + 10.0) {
            basePts = pts;
            baseWall = std::chrono::steady_clock::now();
            clockStarted = true;
        }
        lastPts = pts;
        const double deltaMs = (pts - basePts) * 1000.0;
        const auto due = baseWall + std::chrono::microseconds(static_cast<std::int64_t>(std::max(0.0, deltaMs) * 1000.0));
        while (!stop.load()) {
            if (paused.load()) WaitUntilResumed();
            const auto now = std::chrono::steady_clock::now();
            if (now >= due) return true;
            std::unique_lock<std::mutex> lock(mutex);
            cv.wait_for(lock, std::min(std::chrono::duration_cast<std::chrono::milliseconds>(due - now),
                std::chrono::milliseconds(50)), [&] { return stop.load() || paused.load(); });
        }
        return false;
    }

    void Run() {
        if (!CreateDevice() || !CreateSwapchain(WindowWidth(), WindowHeight()) || !CreateShaders() || !OpenDecoder()) {
            running = false;
            if (readyEvent) SetEvent(readyEvent);
            return;
        }
        running = true;
        std::uint64_t frameIndex = 0;
        while (!stop.load()) {
            ApplyResize();
            AVFrame* decoded = av_frame_alloc();
            if (!decoded) {
                Fail("MEDIA_OUT_OF_MEMORY");
                break;
            }
            std::string error;
            AVFrame* current = decoded;
            (void)current;
            const int status = DecodeNextFrame(decoded, error);
            if (status != 1) {
                av_frame_free(&decoded);
                if (status < 0) Fail(error);
                else Fail("MEDIA_SEEK_FAILED");
                break;
            }
            double pts = frameIndex / (fps > 0.5 ? fps : 30.0);
            if (decoded->best_effort_timestamp != AV_NOPTS_VALUE && format && videoStream >= 0) {
                pts = static_cast<double>(decoded->best_effort_timestamp) * av_q2d(format->streams[videoStream]->time_base);
            }
            ++frameIndex;
            if (stop.load()) {
                av_frame_free(&decoded);
                break;
            }
            if (paused.load()) WaitUntilResumed();
            if (stop.load()) {
                av_frame_free(&decoded);
                break;
            }
            const bool ok = WaitForDue(pts);
            if (!ok) {
                av_frame_free(&decoded);
                break;
            }
            if (!UploadFrame(decoded)) {
                av_frame_free(&decoded);
                break;
            }
            av_frame_free(&decoded);
            hasFrame = true;
            if (!PresentCurrent(true)) break;
            if (!readySignaled) {
                readySignaled = true;
                started = true;
                readyOk = true;
                if (readyEvent) SetEvent(readyEvent);
            }
        }
        running = false;
        if (!readySignaled) {
            started = true;
            readyOk = false;
            if (readyEvent) SetEvent(readyEvent);
        }
        // Release GPU and decoder objects while still on the creating thread.
        rtv.Reset();
        backbuffer.Reset();
        swapchain.Reset();
        vs.Reset();
        ps.Reset();
        cbuffer.Reset();
        sampler.Reset();
        hwTarget.Reset();
        swY.Reset();
        swUV.Reset();
        yView.Reset();
        uvView.Reset();
        DestroyDecoder();
        context.Reset();
        device.Reset();
        cv.notify_all();
    }
};

FfmpegVideoPlayer::FfmpegVideoPlayer() : impl_(std::make_unique<Impl>()) {}

FfmpegVideoPlayer::~FfmpegVideoPlayer() { Stop(); }

bool FfmpegVideoPlayer::Start(HWND host, const std::string& media, int width, int height, bool cover,
    bool paused, std::string& error) {
    Stop();
    if (!LoadFfmpegRuntime()) {
        error = "VIDEO_FFMPEG_UNAVAILABLE";
        return false;
    }
    impl_ = std::make_unique<Impl>();
    impl_->host = host;
    impl_->media = media;
    impl_->initialWidth = width;
    impl_->initialHeight = height;
    impl_->initialCover = cover;
    impl_->cover = cover;
    impl_->initialPaused = paused;
    impl_->paused = paused;
    impl_->readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->readyEvent) {
        error = "VIDEO_EVENT";
        return false;
    }
    impl_->worker = std::thread([impl = impl_.get()] { impl->Run(); });
    const DWORD waited = WaitForSingleObject(impl_->readyEvent, 15000);
    if (waited != WAIT_OBJECT_0 || !impl_->readyOk.load()) {
        error = impl_->ErrorText();
        if (error.empty()) error = waited == WAIT_OBJECT_0 ? "VIDEO_START_FAILED" : "VIDEO_START_TIMEOUT";
        Stop();
        return false;
    }
    return true;
}

void FfmpegVideoPlayer::Stop() {
    if (!impl_) return;
    impl_->stop = true;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->saveRequested = false;
        impl_->saveDone = true;
    }
    impl_->cv.notify_all();
    if (impl_->worker.joinable()) impl_->worker.join();
    if (impl_->readyEvent) {
        CloseHandle(impl_->readyEvent);
        impl_->readyEvent = nullptr;
    }
    impl_->running = false;
}

bool FfmpegVideoPlayer::Running() const { return impl_ && impl_->running.load() && !impl_->failed.load(); }

void FfmpegVideoPlayer::SetPaused(bool paused) {
    if (!impl_) return;
    impl_->paused = paused;
    impl_->cv.notify_all();
}

void FfmpegVideoPlayer::SetCover(bool cover) {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->cover != cover) {
        impl_->cover = cover;
        ++impl_->coverGeneration;
        impl_->cv.notify_all();
    }
}

void FfmpegVideoPlayer::Resize(int width, int height) {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->pendingWidth != width || impl_->pendingHeight != height) {
        impl_->pendingWidth = width;
        impl_->pendingHeight = height;
        ++impl_->resizeGeneration;
        impl_->cv.notify_all();
    }
}

bool FfmpegVideoPlayer::SaveFrame(const std::wstring& path) {
    if (!impl_ || !Running()) return false;
    std::unique_lock<std::mutex> lock(impl_->mutex);
    impl_->savePath = path;
    impl_->saveRequested = true;
    impl_->saveDone = false;
    impl_->saveResult = false;
    impl_->cv.notify_all();
    const bool finished = impl_->cv.wait_for(lock, std::chrono::seconds(10), [&] {
        return impl_->saveDone || impl_->stop.load() || impl_->failed.load();
    });
    impl_->saveRequested = false;
    return finished && impl_->saveResult;
}

std::uint64_t FfmpegVideoPlayer::PresentedFrames() const {
    return impl_ ? impl_->presentedFrames.load(std::memory_order_relaxed) : 0;
}

std::uint64_t FfmpegVideoPlayer::LastPresentTick() const {
    return impl_ ? impl_->lastPresentTick.load(std::memory_order_relaxed) : 0;
}

std::string FfmpegVideoPlayer::FailedError() const {
    if (!impl_) return {};
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->failedError.empty() ? (impl_->readyOk ? std::string() : std::string("VIDEO_START_FAILED")) : impl_->failedError;
}

std::string FfmpegVideoPlayer::Diagnostics() const {
    if (!impl_) return {};
    std::ostringstream out;
    out << "ffmpeg hw=" << (impl_->hwDecode ? 1 : 0) << " flip=" << (impl_->swapFlip ? 1 : 0)
        << " frames=" << impl_->presentedFrames.load();
    return out.str();
}

}  // namespace lume::platform::windows::wallpaper
