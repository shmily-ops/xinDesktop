#pragma once

// Desktop output capture provider (DXGI Desktop Duplication).
//
// The composited desktop is the single source of truth for glass backdrops:
// whatever DWM presents (wallpaper, desktop icons, animated video, fullscreen
// games, Win+D transitions) is sampled without re-implementing Z-order in
// user mode. Ice's own UI windows are excluded from the output capture and
// lower glass surfaces are injected through the existing SurfaceFeed chain.

// Include order note: this header is included from material_engine.cpp inside
// its anonymous namespace, so standard library headers must be included by the
// translation unit before that namespace opens (see material_engine.cpp).

#include "glass-capture.h"
#include "glass-wake.h"
#include "../lume_window_ids.h"

#include <dxgi1_2.h>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace desktop_exclusion {

struct State {
  std::mutex mutex;
  unsigned clients = 0;
  ULONGLONG lastRefresh = 0;
  std::unordered_set<HWND> excluded;
};

inline State& GetState() {
  // Intentionally leaked: capture workers may outlive static destruction.
  static auto* state = new State;
  return *state;
}

// Layers that belong *below* glass must stay capturable so refraction sees
// the actual desktop background and weather overlay.
inline bool Exempt(HWND window) {
  wchar_t name[64]{};
  if (!GetClassNameW(window, name, ARRAYSIZE(name))) return false;
  if (wcscmp(name, L"LumeWeatherEffectOverlay") == 0) return true;
  return GetPropW(window, lume::window_ids::DesktopBottomProp) != nullptr;
}

inline void Refresh(bool force) {
  auto& state = GetState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.clients == 0) return;
  const ULONGLONG now = GetTickCount64();
  if (!force && now - state.lastRefresh < 250) return;
  state.lastRefresh = now;
  struct Scan { DWORD pid; State* state; } scan{GetCurrentProcessId(), &state};
  EnumWindows([](HWND window, LPARAM data) -> BOOL {
    auto& scan = *reinterpret_cast<Scan*>(data);
    if (!IsWindow(window)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != scan.pid) return TRUE;
    if (Exempt(window)) return TRUE;
    DWORD affinity = 0;
    if (GetWindowDisplayAffinity(window, &affinity) && affinity == WDA_EXCLUDEFROMCAPTURE) {
      scan.state->excluded.insert(window);
      return TRUE;
    }
    if (SetWindowDisplayAffinity(window, WDA_EXCLUDEFROMCAPTURE))
      scan.state->excluded.insert(window);
    return TRUE;
  }, reinterpret_cast<LPARAM>(&scan));
}

inline void AddClient() {
  auto& state = GetState();
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    ++state.clients;
  }
  Refresh(true);
}

inline void RemoveClient() {
  auto& state = GetState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.clients == 0 || --state.clients != 0) return;
  for (HWND window : state.excluded) {
    if (!IsWindow(window)) continue;
    DWORD affinity = 0;
    if (GetWindowDisplayAffinity(window, &affinity) && affinity == WDA_EXCLUDEFROMCAPTURE)
      SetWindowDisplayAffinity(window, WDA_NONE);
  }
  state.excluded.clear();
  state.lastRefresh = 0;
}

}  // namespace desktop_exclusion

class DesktopCaptureService;

class DesktopOutput {
 public:
  DesktopOutput(HMONITOR monitor, std::shared_ptr<GlassCaptureRegistry::Graphics> graphics)
      : monitor_(monitor), graphics_(std::move(graphics)) {}

  ~DesktopOutput() {
    stop_.store(true, std::memory_order_release);
    wakeCv_.notify_all();
    if (worker_.joinable()) worker_.join();
    if (clientAdded_.load(std::memory_order_acquire))
      desktop_exclusion::RemoveClient();
  }

  DesktopOutput(const DesktopOutput&) = delete;
  DesktopOutput& operator=(const DesktopOutput&) = delete;

  void Start() {
    bounds_ = {};
    lastRequested_.store(GetTickCount64(), std::memory_order_release);
    desktop_exclusion::AddClient();
    clientAdded_.store(true, std::memory_order_release);
    worker_ = std::thread([this] { Run(); });
  }

  // Wake the capture worker and mark this output as in use. Scenes call this
  // on every rendered frame while they consume the desktop texture; after a
  // short idle period the worker stops acquiring until the next Touch().
  void Touch() {
    lastRequested_.store(GetTickCount64(), std::memory_order_release);
    wakeCv_.notify_all();
  }

  bool Ready() const { return ready_.load(std::memory_order_acquire); }
  bool Failed() const { return failed_.load(std::memory_order_acquire); }
  HRESULT Error() const { return error_.load(std::memory_order_acquire); }
  ULONGLONG RetryAfter() const { return retryAfter_.load(std::memory_order_acquire); }
  ULONGLONG Revision() const { return revision_.load(std::memory_order_acquire); }
  RECT Bounds() const { return bounds_; }
  HMONITOR Monitor() const { return monitor_; }

  // Caller must hold the shared immediate-context mutex while reading the raw
  // view pointer; the worker only replaces it under the same mutex.
  ID3D11ShaderResourceView* View() const { return view_.Get(); }

  std::shared_ptr<lume_glass::FrameNotifications> notifications() const { return notifications_; }

 private:
  static constexpr ULONGLONG kIdleThresholdMs = 350;
  static constexpr ULONGLONG kReleaseDuplicationMs = 2000;

  void Fail(HRESULT error) {
    error_.store(error, std::memory_order_release);
    retryAfter_.store(GetTickCount64() + 5000, std::memory_order_release);
    failed_.store(true, std::memory_order_release);
    notifications_->Notify();
  }

  bool ResolveDuplication(ComPtr<IDXGIOutputDuplication>* duplication, RECT* bounds) {
    ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(graphics_->device.As(&dxgiDevice))) return false;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(&adapter))) return false;
    for (UINT index = 0;; ++index) {
      ComPtr<IDXGIOutput> output;
      const HRESULT enumerated = adapter->EnumOutputs(index, output.GetAddressOf());
      if (enumerated == DXGI_ERROR_NOT_FOUND) break;
      if (FAILED(enumerated)) break;
      DXGI_OUTPUT_DESC description{};
      if (FAILED(output->GetDesc(&description)) || !description.AttachedToDesktop ||
          description.Monitor != monitor_) continue;
      ComPtr<IDXGIOutput1> output1;
      if (FAILED(output.As(&output1))) continue;
      const HRESULT result = output1->DuplicateOutput(graphics_->device.Get(), duplication->GetAddressOf());
      if (FAILED(result)) {
        error_.store(result, std::memory_order_release);
        return false;
      }
      *bounds = description.DesktopCoordinates;
      return true;
    }
    return false;
  }

  void CopyRect(ID3D11Texture2D* source, const RECT& rect, UINT width, UINT height) {
    RECT clamped{};
    const RECT surface{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    if (!IntersectRect(&clamped, &rect, &surface) || IsRectEmpty(&clamped)) return;
    D3D11_BOX box{static_cast<UINT>(clamped.left), static_cast<UINT>(clamped.top), 0,
        static_cast<UINT>(clamped.right), static_cast<UINT>(clamped.bottom), 1};
    graphics_->context->CopySubresourceRegion(texture_.Get(), 0,
        static_cast<UINT>(clamped.left), static_cast<UINT>(clamped.top), 0, source, 0, &box);
  }

  void Run() {
    ComPtr<IDXGIOutputDuplication> duplication;
    RECT bounds{};
    bool boundsPublished = false;
    bool haveFrame = false;
    bool needFullCopy = true;
    ULONGLONG lastExclusion = 0;
    while (!stop_.load(std::memory_order_acquire)) {
      const ULONGLONG now = GetTickCount64();
      const ULONGLONG lastRequested = lastRequested_.load(std::memory_order_acquire);
      if (now - lastRequested > kIdleThresholdMs) {
        if (duplication && now - lastRequested > kReleaseDuplicationMs) {
          // No scene is rendering from this output. Drop the duplication so
          // other capture apps are not blocked by an idle provider; the next
          // Touch() recreates it and performs a full refresh.
          duplication.Reset();
          needFullCopy = true;
        }
        std::unique_lock<std::mutex> lock(wakeMutex_);
        wakeCv_.wait_for(lock, std::chrono::milliseconds(50), [this] {
          return stop_.load(std::memory_order_acquire) ||
              GetTickCount64() - lastRequested_.load(std::memory_order_acquire) <= kIdleThresholdMs;
        });
        continue;
      }
      if (!duplication) {
        HRESULT created = S_OK;
        if (!ResolveDuplication(&duplication, &bounds)) {
          created = error_.load(std::memory_order_acquire);
          if (created == S_OK) created = DXGI_ERROR_NOT_FOUND;
          Fail(created);
          return;
        }
        needFullCopy = true;
        if (!boundsPublished) {
          bounds_ = bounds;
          boundsPublished = true;
        }
      }
      if (now - lastExclusion >= 250) {
        desktop_exclusion::Refresh(false);
        lastExclusion = now;
      }
      DXGI_OUTDUPL_FRAME_INFO frameInfo{};
      ComPtr<IDXGIResource> resource;
      const HRESULT acquired = duplication->AcquireNextFrame(100, &frameInfo, resource.GetAddressOf());
      if (acquired == DXGI_ERROR_WAIT_TIMEOUT) continue;
      if (FAILED(acquired)) {
        Fail(acquired);
        return;
      }
      bool copied = false;
      bool ok = true;
      HRESULT error = S_OK;
      {
        ComPtr<ID3D11Texture2D> source;
        error = resource.As(&source);
        if (FAILED(error)) {
          ok = false;
        } else {
          D3D11_TEXTURE2D_DESC sourceDesc{};
          source->GetDesc(&sourceDesc);
          if (sourceDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
            ok = false;
            error = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
          } else {
            std::lock_guard<lume::material::ContextMutex> lock(graphics_->contextMutex);
            if (!texture_) {
              D3D11_TEXTURE2D_DESC desc{};
              desc.Width = sourceDesc.Width;
              desc.Height = sourceDesc.Height;
              desc.MipLevels = 1;
              desc.ArraySize = 1;
              desc.Format = sourceDesc.Format;
              desc.SampleDesc.Count = 1;
              desc.Usage = D3D11_USAGE_DEFAULT;
              desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
              if (FAILED(graphics_->device->CreateTexture2D(&desc, nullptr, texture_.GetAddressOf())) ||
                  FAILED(graphics_->device->CreateShaderResourceView(texture_.Get(), nullptr, view_.GetAddressOf()))) {
                texture_.Reset();
                view_.Reset();
                ok = false;
                error = E_OUTOFMEMORY;
              } else {
                needFullCopy = true;
              }
            }
            if (ok) {
              D3D11_TEXTURE2D_DESC retained{};
              texture_->GetDesc(&retained);
              if (retained.Width != sourceDesc.Width || retained.Height != sourceDesc.Height) {
                ok = false;
                error = DXGI_ERROR_ACCESS_LOST;
              } else if (needFullCopy || !haveFrame) {
                graphics_->context->CopyResource(texture_.Get(), source.Get());
                copied = true;
                needFullCopy = false;
                haveFrame = true;
              } else {
                if (frameInfo.pDirtyRects && frameInfo.DirtyRectsCount) {
                  for (UINT i = 0; i < frameInfo.DirtyRectsCount; ++i) {
                    CopyRect(source.Get(), frameInfo.pDirtyRects[i], sourceDesc.Width, sourceDesc.Height);
                    copied = true;
                  }
                }
                if (frameInfo.pMoveRects && frameInfo.MoveRectsCount) {
                  for (UINT i = 0; i < frameInfo.MoveRectsCount; ++i) {
                    CopyRect(source.Get(), frameInfo.pMoveRects[i].DestRect,
                        sourceDesc.Width, sourceDesc.Height);
                    copied = true;
                  }
                }
              }
            }
          }
        }
        duplication->ReleaseFrame();
      }
      if (!ok) {
        Fail(error);
        return;
      }
      if (copied) {
        revision_.fetch_add(1, std::memory_order_acq_rel);
        if (!ready_.load(std::memory_order_acquire))
          ready_.store(true, std::memory_order_release);
        notifications_->Notify();
      }
    }
  }

  HMONITOR monitor_ = nullptr;
  std::shared_ptr<GlassCaptureRegistry::Graphics> graphics_;
  RECT bounds_{};
  std::atomic<bool> stop_{false};
  std::atomic<bool> clientAdded_{false};
  std::atomic<bool> ready_{false};
  std::atomic<bool> failed_{false};
  std::atomic<HRESULT> error_{S_OK};
  std::atomic<ULONGLONG> retryAfter_{0};
  std::atomic<ULONGLONG> lastRequested_{0};
  std::atomic<ULONGLONG> revision_{0};
  std::shared_ptr<lume_glass::FrameNotifications> notifications_ =
      std::make_shared<lume_glass::FrameNotifications>();
  ComPtr<ID3D11Texture2D> texture_;
  ComPtr<ID3D11ShaderResourceView> view_;
  std::thread worker_;
  std::mutex wakeMutex_;
  std::condition_variable wakeCv_;
};

class DesktopCaptureService {
 public:
  std::shared_ptr<DesktopOutput> Acquire(HMONITOR monitor,
      const std::shared_ptr<GlassCaptureRegistry::Graphics>& graphics,
      ULONGLONG* retryAfter = nullptr) {
    if (!monitor || !graphics || !graphics->device) return nullptr;
    if (!SupportsMonitor(monitor, graphics)) return nullptr;
    std::lock_guard<std::mutex> lock(mutex_);
    const Key key{graphics->identity, reinterpret_cast<std::uintptr_t>(monitor)};
    const auto found = outputs_.find(key);
    if (found != outputs_.end()) {
      if (found->second->Failed()) {
        if (retryAfter) *retryAfter = found->second->RetryAfter();
        return nullptr;
      }
      return found->second;
    }
    auto output = std::make_shared<DesktopOutput>(monitor, graphics);
    try {
      output->Start();
    } catch (...) {
      return nullptr;
    }
    outputs_.emplace(key, output);
    return output;
  }

  // Destroy outputs no scene references. Must be called without holding the
  // shared immediate-context mutex because the worker thread may be finishing
  // a copy and the destructor joins it.
  void Prune() {
    std::vector<std::shared_ptr<DesktopOutput>> retired;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (auto it = outputs_.begin(); it != outputs_.end();) {
        if (it->second.use_count() == 1) {
          retired.push_back(std::move(it->second));
          it = outputs_.erase(it);
        } else {
          ++it;
        }
      }
    }
    retired.clear();
  }

  unsigned Count() {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<unsigned>(outputs_.size());
  }

 private:
  using Key = std::pair<std::uint64_t, std::uintptr_t>;

  static bool SupportsMonitor(HMONITOR monitor,
      const std::shared_ptr<GlassCaptureRegistry::Graphics>& graphics) {
    ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(graphics->device.As(&dxgiDevice))) return false;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(&adapter))) return false;
    for (UINT index = 0;; ++index) {
      ComPtr<IDXGIOutput> output;
      const HRESULT enumerated = adapter->EnumOutputs(index, output.GetAddressOf());
      if (enumerated == DXGI_ERROR_NOT_FOUND) break;
      if (FAILED(enumerated)) break;
      DXGI_OUTPUT_DESC description{};
      if (SUCCEEDED(output->GetDesc(&description)) && description.AttachedToDesktop &&
          description.Monitor == monitor) return true;
    }
    return false;
  }

  std::mutex mutex_;
  std::map<Key, std::shared_ptr<DesktopOutput>> outputs_;
};

inline DesktopCaptureService& g_desktopCaptureService = *new DesktopCaptureService;

inline bool DesktopBackdropRequested() {
  wchar_t value[16]{};
  const DWORD length = GetEnvironmentVariableW(L"LUME_GLASS_BACKDROP", value, ARRAYSIZE(value));
  if (length == 0 || length >= ARRAYSIZE(value)) return false;
  return _wcsicmp(value, L"desktop") == 0 || _wcsicmp(value, L"auto") == 0;
}
