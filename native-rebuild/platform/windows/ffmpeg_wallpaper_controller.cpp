#include "platform/windows/ffmpeg_wallpaper_controller.h"
#include "platform/windows/display_monitors.h"
#include "platform/windows/text_util.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "platform/windows/wallpaper/ffmpeg_video_player.h"
#include "platform/windows/wallpaper/static_image.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>
#include <utility>

namespace lume::platform::windows {
namespace {
constexpr wchar_t kHostClass[] = L"Lume.Native.WallpaperHost";
constexpr ULONGLONG kPlaybackStallMs = 12000;

bool OwnedWindow(HWND window) {
    DWORD processId = 0;
    return window && IsWindow(window) &&
        GetWindowThreadProcessId(window, &processId) != 0 &&
        processId == GetCurrentProcessId();
}

std::optional<std::wstring> FromUtf8(const std::string& value) {
    if (value.empty() || value.size() > 32767 || value.find('\0') != std::string::npos) return {};
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), result.data(), length)) return {};
    return result;
}

using lume::text::Utf8;

std::optional<std::filesystem::path> LocalFile(const std::wstring& value) {
    if (value.empty() || value.find(L'\0') != std::wstring::npos) return {};
    if (value.find(L"\\\\") == 0 || value.find(L"//") == 0 ||
        value.find(L"://") != std::wstring::npos || value.find(L':', 2) != std::wstring::npos) return {};
    std::error_code error;
    auto path = std::filesystem::weakly_canonical(std::filesystem::path(value), error);
    if (error || !path.is_absolute() || path.wstring().find(L"\\\\") == 0) return {};
    const auto drive = GetDriveTypeW(path.root_path().c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK &&
        drive != DRIVE_CDROM) return {};
    if (!std::filesystem::is_regular_file(path, error) || error) return {};
    return path;
}

bool SamePath(const std::string& left, const std::string& right) {
    if (left.find("http://") == 0 || right.find("http://") == 0) return left == right;
    const auto a = FromUtf8(left);
    const auto b = FromUtf8(right);
    if (!a || !b) return false;
    const auto ap = std::filesystem::path(*a).lexically_normal().wstring();
    const auto bp = std::filesystem::path(*b).lexically_normal().wstring();
    return CompareStringOrdinal(ap.c_str(), -1, bp.c_str(), -1, TRUE) == CSTR_EQUAL;
}

void PumpHostMessages(HWND host) {
    if (!OwnedWindow(host)) return;
    MSG message{};
    while (PeekMessageW(&message, host, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void BriefWait(HWND host, DWORD milliseconds) {
    PumpHostMessages(host);
    Sleep(milliseconds);
}

const wallpaper::StaticImage* HostImage(HWND window) {
    return reinterpret_cast<const wallpaper::StaticImage*>(GetWindowLongPtrW(window, GWLP_USERDATA));
}

LRESULT CALLBACK WallpaperHostProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_ERASEBKGND) return 1;
    if (const auto* image = HostImage(window)) {
        if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            if (const auto dc = BeginPaint(window, &paint)) {
                RECT client{};
                GetClientRect(window, &client);
                wallpaper::PaintStaticImage(dc, client, *image);
                EndPaint(window, &paint);
            }
            return 0;
        }
        if (message == WM_PRINTCLIENT) {
            RECT client{};
            GetClientRect(window, &client);
            wallpaper::PaintStaticImage(reinterpret_cast<HDC>(wparam), client, *image);
            return 0;
        }
    }
    if (message == WM_SIZE) {
        RECT client{};
        GetClientRect(window, &client);
        for (auto child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            SetWindowPos(child, nullptr, 0, 0, client.right, client.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

bool RegisterHostClass() {
    WNDCLASSEXW existing{};
    existing.cbSize = sizeof(existing);
    if (GetClassInfoExW(GetModuleHandleW(nullptr), kHostClass, &existing)) return true;
    WNDCLASSEXW descriptor{};
    descriptor.cbSize = sizeof(descriptor);
    descriptor.hInstance = GetModuleHandleW(nullptr);
    descriptor.lpfnWndProc = WallpaperHostProcedure;
    descriptor.lpszClassName = kHostClass;
    return RegisterClassExW(&descriptor) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

struct DesktopParent {
    HWND parent = nullptr;
    HWND shellView = nullptr;
    HWND worker = nullptr;
    bool raised = false;
};

DesktopParent FindDesktopParent(bool refresh = false) {
    DesktopParent result;
    const auto progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return result;
    const auto spawn = [&] {
        DWORD_PTR reply = 0;
        SendMessageTimeoutW(progman, 0x052C, 0xD, 1, SMTO_ABORTIFHUNG | SMTO_NORMAL, 1000, &reply);
    };
    if (refresh) spawn();
    const auto discover = [&] {
        result = {};
        result.shellView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
        EnumWindows([](HWND top, LPARAM context) -> BOOL {
            auto& target = *reinterpret_cast<DesktopParent*>(context);
            const auto view = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
            if (view) {
                target.shellView = view;
                target.worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&result));
        if ((GetWindowLongPtrW(progman, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0 &&
            result.shellView) {
            const auto worker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
            if (worker) {
                result.worker = worker;
                result.parent = progman;
                result.raised = true;
                return;
            }
        }
        result.parent = result.worker;
    };
    discover();
    if (!result.parent && !refresh) {
        spawn();
        discover();
    }
    return result;
}

bool IsStaticImage(const std::filesystem::path& path) {
    auto extension = path.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](wchar_t character) { return static_cast<wchar_t>(std::towlower(character)); });
    return extension == L".jpg" || extension == L".jpeg" || extension == L".png" ||
        extension == L".bmp" || extension == L".gif" || extension == L".webp";
}

bool IsVideoMedia(const std::string& value) {
    const auto dot = value.find_last_of('.');
    if (dot == std::string::npos) return false;
    auto extension = value.substr(dot);
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return extension == ".mp4" || extension == ".webm" || extension == ".mov" ||
        extension == ".m4v" || extension == ".mkv" || extension == ".avi";
}

bool ValidMediaPrefix(const std::string& prefix) {
    constexpr char origin[] = "http://127.0.0.1:";
    if (prefix.size() > 256 || prefix.compare(0, sizeof(origin) - 1, origin) != 0 ||
        prefix.back() != '/') return false;
    const auto start = sizeof(origin) - 1;
    const auto slash = prefix.find('/', start);
    if (slash == std::string::npos || slash == start || slash - start > 5) return false;
    unsigned port = 0;
    for (auto index = start; index < slash; ++index) {
        if (prefix[index] < '0' || prefix[index] > '9') return false;
        port = port * 10u + static_cast<unsigned>(prefix[index] - '0');
    }
    if (port == 0 || port > 65535 || slash + 17 > prefix.size()) return false;
    for (auto index = slash + 1; index < prefix.size() - 1; ++index) {
        const auto character = prefix[index];
        if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
              (character >= '0' && character <= '9') || character == '-' || character == '_')) return false;
    }
    return true;
}

bool AllowedMediaExtension(const std::string& value) {
    auto extension = value.substr(value.find_last_of('.') == std::string::npos
        ? value.size() : value.find_last_of('.'));
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return extension == ".mp4" || extension == ".webm" || extension == ".mov" ||
        extension == ".m4v" || extension == ".mkv" || extension == ".avi" ||
        extension == ".jpg" || extension == ".jpeg" || extension == ".png" ||
        extension == ".bmp" || extension == ".gif" || extension == ".webp";
}

bool IsExpectedWindowParent(HWND window) {
    std::array<wchar_t, 64> className{};
    if (!IsWindow(window) || !GetClassNameW(window, className.data(),
        static_cast<int>(className.size()))) return false;
    return _wcsicmp(className.data(), L"WorkerW") == 0 || _wcsicmp(className.data(), L"Progman") == 0;
}

struct Player {
    HWND host = nullptr;
    std::string media;
    bool videoMedia = false;
    bool loaded = false;
    bool paused = false;
    int volume = 0;
    bool cover = true;
    std::uint64_t identity = 0;
    std::uint64_t observedFrames = 0;
    ULONGLONG progressAt = 0;
    // Native static backend.
    std::unique_ptr<wallpaper::StaticImage> image;
    std::optional<wallpaper::StaticImageSource> source;
    // Native video backend (in-shell decode, in-shell presentation).
    std::unique_ptr<wallpaper::FfmpegVideoPlayer> video;
    // Static image fade ownership.
    std::unique_ptr<Player> outgoing;
    ULONGLONG fadeBegan = 0;
    DWORD fadeMs = 0;
    bool temporaryLayer = false;

    bool Native() const { return image != nullptr; }
    bool Running() const { return video && video->Running(); }
    bool Active() const { return Native() ? OwnedWindow(host) : Running(); }
    void ResetProgress() { observedFrames = video ? video->PresentedFrames() : 0; progressAt = 0; }
    ~Player() {
        if (video) video->Stop();
        video.reset();
        if (OwnedWindow(host)) {
            if (GetWindowThreadProcessId(host, nullptr) == GetCurrentThreadId()) DestroyWindow(host);
            else {
                DWORD_PTR ignored = 0;
                SendMessageTimeoutW(host, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG, 300, &ignored);
            }
        }
    }
};

}  // namespace

struct FfmpegWallpaperController::Impl {
    HWND verificationParent = nullptr;
    DWORD ownerThread = 0;
    const std::atomic<bool>* cancellation = nullptr;
    std::vector<std::string> trustedMediaPrefixes;
    std::map<std::string, wallpaper::StaticImageSource> staticSources;
    std::map<std::uint64_t, std::unique_ptr<Player>> players;
    std::string error;
    bool rollingBack = false;
    std::uint64_t nextIdentity = 0;

    bool Fail(const char* value) { error = value; return false; }
    void ReleaseIdleRuntime() {
        for (const auto& item : players) {
            if (item.second->video) return;
        }
        if (!wallpaper::FfmpegRuntimeLoaded()) return;
        const bool unloaded = wallpaper::UnloadFfmpegRuntime();
        // Shell is idle now (fullscreen release, failed start, or last stop);
        // return decoder heap pages and file-backed module pages to standby.
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        diag::Log("wallpaper", unloaded
            ? "video runtime unloaded after last player stopped"
            : "video runtime still mapped after last player stopped");
    }
    bool Cancelled() const {
        return !rollingBack && cancellation && cancellation->load(std::memory_order_relaxed);
    }
    bool CheckCancellation() { return !Cancelled() || Fail("MPV_CANCELLED"); }
    bool CheckThread() {
        if (!ownerThread) ownerThread = GetCurrentThreadId();
        return ownerThread == GetCurrentThreadId() || Fail("MPV_WRONG_THREAD");
    }
    std::optional<MpvDisplay> FindDisplay(std::uint64_t id) {
        for (const auto& display : EnumerateMpvDisplays()) {
            if (id && display.id == id) return display;
        }
        Fail("MPV_DISPLAY_NOT_FOUND");
        return {};
    }
    Player* FindPlayer(std::uint64_t id) {
        const auto found = players.find(id);
        if (found == players.end() || !found->second->Active()) {
            Fail("MPV_NOT_RUNNING");
            return nullptr;
        }
        return found->second.get();
    }

    bool TargetSize(const MpvDisplay& display, int& width, int& height) {
        RECT target = display.bounds;
        if (verificationParent) {
            if (!OwnedWindow(verificationParent)) return Fail("MPV_VERIFICATION_PARENT_NOT_OWNED");
            if (!GetClientRect(verificationParent, &target)) return Fail("MPV_HOST_BOUNDS_FAILED");
        }
        width = target.right - target.left;
        height = target.bottom - target.top;
        return (width > 0 && height > 0) || Fail("MPV_HOST_BOUNDS_FAILED");
    }

    wallpaper::StaticImageLoad LoadNative(const std::string& media,
        const wallpaper::StaticImageSource* source, int width, int height, bool cover,
        std::unique_ptr<wallpaper::StaticImage>& output) {
        const auto hint = FromUtf8(media);
        if (!hint) { Fail("STATIC_IMAGE_PATH_INVALID"); return wallpaper::StaticImageLoad::Failed; }
        auto image = std::make_unique<wallpaper::StaticImage>();
        std::string detail;
        const auto result = wallpaper::LoadStaticImage(*hint, source, width, height, cover,
            rollingBack ? nullptr : cancellation, *image, detail);
        if (result == wallpaper::StaticImageLoad::Loaded) output = std::move(image);
        else if (result == wallpaper::StaticImageLoad::Failed)
            Fail(Cancelled() ? "MPV_CANCELLED" : "STATIC_IMAGE_DECODE_FAILED");
        return result;
    }

    void ShowNative(Player& player) {
        SetWindowLongPtrW(player.host, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(player.image.get()));
        InvalidateRect(player.host, nullptr, FALSE);
        UpdateWindow(player.host);
    }

    bool RefitNative(Player& player, bool cover, bool force) {
        RECT client{};
        if (!OwnedWindow(player.host) || !GetClientRect(player.host, &client))
            return Fail("MPV_HOST_WINDOW_LOST");
        if (!force && cover == player.cover && client.right == player.image->canvasWidth &&
            client.bottom == player.image->canvasHeight) return true;
        std::unique_ptr<wallpaper::StaticImage> image;
        if (LoadNative(player.media, player.source ? &*player.source : nullptr,
            client.right, client.bottom, cover, image) != wallpaper::StaticImageLoad::Loaded) {
            if (error.empty()) Fail("STATIC_IMAGE_DECODE_FAILED");
            return false;
        }
        auto previous = std::move(player.image);
        player.image = std::move(image);
        player.cover = cover;
        ShowNative(player);
        return true;
    }

    void FinishFade(Player& player) {
        if (!player.outgoing) return;
        if (OwnedWindow(player.host)) {
            SetLayeredWindowAttributes(player.host, 0, 255, LWA_ALPHA);
            if (player.temporaryLayer && GetParent(player.host) == GetParent(player.outgoing->host)) {
                const auto style = GetWindowLongPtrW(player.host, GWL_EXSTYLE);
                SetWindowLongPtrW(player.host, GWL_EXSTYLE,
                    style & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
                RedrawWindow(player.host, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            }
        }
        player.outgoing.reset();
        player.fadeBegan = 0;
    }

    bool PresentStatic(Player& player, const MpvDisplay& display, int fadeMs) {
        if (!fadeMs) return Attach(player, display);
        auto& old = players.at(display.id);
        if (!Attach(player, display, false)) return false;
        if (!OwnedWindow(old->host) || GetParent(old->host) != GetParent(player.host))
            return Attach(player, display);
        const auto style = GetWindowLongPtrW(player.host, GWL_EXSTYLE);
        player.temporaryLayer = !(style & WS_EX_LAYERED);
        if (player.temporaryLayer) SetWindowLongPtrW(player.host, GWL_EXSTYLE, style | WS_EX_LAYERED);
        if (!SetLayeredWindowAttributes(player.host, 0, 0, LWA_ALPHA) ||
            !SetWindowPos(old->host, player.host, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) {
            SetLayeredWindowAttributes(player.host, 0, 255, LWA_ALPHA);
            SetWindowLongPtrW(player.host, GWL_EXSTYLE, style);
            return Attach(player, display);
        }
        if (!Attach(player, display)) return false;
        player.fadeMs = static_cast<DWORD>(fadeMs);
        player.outgoing = std::move(old);
        return true;
    }

    bool StartNative(std::uint64_t id, const MpvDisplay& display, const std::string& media,
        std::unique_ptr<wallpaper::StaticImage> image,
        std::optional<wallpaper::StaticImageSource> source, int fadeMs) {
        const auto found = players.find(id);
        Player* existing = found == players.end() ? nullptr : found->second.get();
        if (!fadeMs && existing && existing->Native() && OwnedWindow(existing->host)) {
            if (!Attach(*existing, display)) return false;
            auto previous = std::move(existing->image);
            existing->image = std::move(image);
            existing->source = std::move(source);
            existing->media = media;
            ShowNative(*existing);
            error.clear();
            return true;
        }
        if (!CheckCancellation()) return false;
        if (!RegisterHostClass()) return Fail("MPV_HOST_CLASS_FAILED");
        auto player = std::make_unique<Player>();
        if (existing) {
            player->volume = existing->volume;
            player->cover = existing->cover;
            player->paused = existing->paused;
        }
        player->host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kHostClass, L"",
            WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, -32000, -32000, 1, 1, nullptr, nullptr,
            GetModuleHandleW(nullptr), nullptr);
        if (!player->host) return Fail("MPV_HOST_WINDOW_FAILED");
        player->image = std::move(image);
        player->source = std::move(source);
        player->media = media;
        player->loaded = true;
        SetWindowLongPtrW(player->host, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(player->image.get()));
        if (!PresentStatic(*player, display, fadeMs)) return false;
        ShowNative(*player);
        if (existing && !player->outgoing) StopPlayer(*existing);
        players[id] = std::move(player);
        ReleaseIdleRuntime();
        error.clear();
        return true;
    }

    bool Attach(Player& player, const MpvDisplay& display, bool show = true) {
        if (!OwnedWindow(player.host)) return Fail("MPV_HOST_WINDOW_LOST");
        DesktopParent desktop;
        RECT target = display.bounds;
        if (verificationParent) {
            if (!OwnedWindow(verificationParent)) return Fail("MPV_VERIFICATION_PARENT_NOT_OWNED");
            desktop.parent = verificationParent;
            if (!GetClientRect(verificationParent, &target)) return Fail("MPV_HOST_BOUNDS_FAILED");
        } else {
            const auto parent = GetParent(player.host);
            desktop = FindDesktopParent();
            if (desktop.parent && !IsWindowVisible(desktop.parent)) {
                const auto hidden = desktop.parent;
                desktop = FindDesktopParent(true);
                if (desktop.parent && !IsWindowVisible(desktop.parent)) {
                    ShowWindow(desktop.parent, SW_SHOWNA);
                    diag::Log("wallpaper", "desktop wallpaper layer was hidden; shown again");
                } else if (desktop.parent != hidden) {
                    diag::Log("wallpaper", "desktop wallpaper layer was hidden; Explorer made a new one");
                }
            }
            if (!desktop.parent && IsExpectedWindowParent(parent) && IsWindowVisible(parent)) {
                desktop.parent = parent;
                std::array<wchar_t, 64> className{};
                GetClassNameW(parent, className.data(), static_cast<int>(className.size()));
                desktop.raised = _wcsicmp(className.data(), L"Progman") == 0;
            }
            if (!desktop.parent) return Fail("MPV_DESKTOP_NOT_READY");
            RECT parentBounds{};
            if (!GetWindowRect(desktop.parent, &parentBounds)) return Fail("MPV_HOST_BOUNDS_FAILED");
            OffsetRect(&target, -parentBounds.left, -parentBounds.top);
        }
        if (target.right <= target.left || target.bottom <= target.top) return Fail("MPV_HOST_BOUNDS_FAILED");
        const bool reparent = GetParent(player.host) != desktop.parent;
        if (reparent) {
            auto style = GetWindowLongPtrW(player.host, GWL_STYLE);
            style = (style | WS_CHILD) & ~static_cast<LONG_PTR>(WS_POPUP);
            SetWindowLongPtrW(player.host, GWL_STYLE, style);
            auto extended = GetWindowLongPtrW(player.host, GWL_EXSTYLE);
            if (desktop.raised) extended |= WS_EX_LAYERED;
            else extended &= ~static_cast<LONG_PTR>(WS_EX_LAYERED);
            SetWindowLongPtrW(player.host, GWL_EXSTYLE, extended);
            if (desktop.raised && !SetLayeredWindowAttributes(player.host, 0, 255, LWA_ALPHA))
                return Fail("MPV_DESKTOP_ATTACH_FAILED");
            SetLastError(ERROR_SUCCESS);
            if (!SetParent(player.host, desktop.parent) && GetLastError() != ERROR_SUCCESS)
                return Fail("MPV_DESKTOP_ATTACH_FAILED");
        }
        RECT before{};
        const bool haveBounds = GetWindowRect(player.host, &before) != FALSE;
        if (haveBounds) MapWindowPoints(nullptr, desktop.parent, reinterpret_cast<POINT*>(&before), 2);
        const bool moved = !haveBounds || !EqualRect(&before, &target);
        const bool ownVisible = (GetWindowLongPtrW(player.host, GWL_STYLE) & WS_VISIBLE) != 0;
        if ((reparent || moved || ownVisible != show) && !SetWindowPos(player.host, nullptr, target.left, target.top,
            target.right - target.left, target.bottom - target.top,
            SWP_NOZORDER | SWP_NOACTIVATE | (reparent ? SWP_FRAMECHANGED : 0) |
            (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW)))
            return Fail("MPV_DESKTOP_ATTACH_FAILED");
        if (desktop.raised && desktop.shellView) {
            std::vector<std::pair<std::uint64_t, HWND>> desktopHosts;
            bool currentHostIncluded = false;
            for (const auto& [id, existing] : players) {
                const auto host = id == display.id ? player.host : existing->host;
                if (!OwnedWindow(host) || GetParent(host) != desktop.parent) continue;
                desktopHosts.emplace_back(id, host);
                currentHostIncluded = currentHostIncluded || id == display.id;
            }
            if (!currentHostIncluded) desktopHosts.emplace_back(display.id, player.host);
            std::sort(desktopHosts.begin(), desktopHosts.end(), [](const auto& left, const auto& right) {
                return left.first < right.first;
            });
            HWND insertAfter = desktop.shellView;
            for (const auto& entry : desktopHosts) {
                if (GetWindow(entry.second, GW_HWNDPREV) != insertAfter &&
                    !SetWindowPos(entry.second, insertAfter, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE))
                    return Fail("MPV_DESKTOP_ATTACH_FAILED");
                insertAfter = entry.second;
            }
            if (desktop.worker && GetWindow(desktop.worker, GW_HWNDNEXT))
                SetWindowPos(desktop.worker, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        if (GetParent(player.host) != desktop.parent) return Fail("MPV_DESKTOP_ATTACH_FAILED");
        RECT actual{};
        if (!GetWindowRect(player.host, &actual)) return Fail("MPV_DESKTOP_ATTACH_FAILED");
        MapWindowPoints(nullptr, desktop.parent, reinterpret_cast<POINT*>(&actual), 2);
        if (actual.left != target.left || actual.top != target.top ||
            actual.right != target.right || actual.bottom != target.bottom)
            return Fail("MPV_DESKTOP_ATTACH_FAILED");
        if (player.video) {
            RECT client{};
            if (GetClientRect(player.host, &client) && client.right > 0 && client.bottom > 0)
                player.video->Resize(client.right, client.bottom);
        }
        return true;
    }

    bool ResolveMedia(const std::string& path, std::string& media, bool& localVideo) {
        if (path.find("http://") == 0 || path.find("https://") == 0) {
            const auto prefix = std::find_if(trustedMediaPrefixes.begin(), trustedMediaPrefixes.end(),
                [&](const std::string& item) { return path.compare(0, item.size(), item) == 0; });
            if (prefix == trustedMediaPrefixes.end() || path.size() > 2048 || !AllowedMediaExtension(path))
                return Fail("MPV_MEDIA_URL_REJECTED");
            const auto tail = path.substr(prefix->size());
            if (tail.empty() || tail == "." || tail == ".." || tail.find("..") != std::string::npos)
                return Fail("MPV_MEDIA_URL_REJECTED");
            for (const auto character : tail) {
                if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                      (character >= '0' && character <= '9') || character == '-' || character == '_' ||
                      character == '.')) return Fail("MPV_MEDIA_URL_REJECTED");
            }
            media = path;
            localVideo = false;
            return true;
        }
        const auto wide = FromUtf8(path);
        const auto source = wide ? LocalFile(*wide) : std::nullopt;
        if (!source) return Fail("MPV_MEDIA_NOT_FOUND");
        media = Utf8(source->wstring());
        if (media.empty() || !AllowedMediaExtension(media)) return Fail("MPV_MEDIA_PATH_INVALID");
        localVideo = !IsStaticImage(*source);
        return true;
    }

    void StopPlayer(Player& player) {
        player.outgoing.reset();
        if (player.video) {
            player.video->Stop();
            player.video.reset();
        }
        if (OwnedWindow(player.host)) DestroyWindow(player.host);
        player.host = nullptr;
        player.image.reset();
        player.source.reset();
        player.loaded = false;
    }

    bool StartVideo(std::uint64_t id, const MpvDisplay& display, const std::string& media) {
        const auto found = players.find(id);
        Player* existing = found == players.end() ? nullptr : found->second.get();
        if (existing && existing->Running() && SamePath(existing->media, media) && OwnedWindow(existing->host)) {
            return Attach(*existing, display);
        }
        if (!CheckCancellation()) return false;
        if (verificationParent && !OwnedWindow(verificationParent))
            return Fail("MPV_VERIFICATION_PARENT_NOT_OWNED");
        if (!RegisterHostClass()) return Fail("MPV_HOST_CLASS_FAILED");
        auto player = std::make_unique<Player>();
        if (existing) {
            player->volume = existing->volume;
            player->cover = existing->cover;
            player->paused = existing->paused;
        }
        player->host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kHostClass, L"",
            WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, -32000, -32000, 1, 1, nullptr, nullptr,
            GetModuleHandleW(nullptr), nullptr);
        if (!player->host) return Fail("MPV_HOST_WINDOW_FAILED");
        if (!Attach(*player, display, false)) return false;
        int width = 0, height = 0;
        if (!TargetSize(display, width, height)) return false;
        const auto startedAt = GetTickCount64();
        player->video = std::make_unique<wallpaper::FfmpegVideoPlayer>();
        std::string detail;
        if (!player->video->Start(player->host, media, width, height, player->cover, player->paused, detail)) {
            diag::Log("wallpaper", "native video start failed: " + detail);
            return Fail("MPV_PLAYER_START_FAILED");
        }
        player->videoMedia = true;
        player->loaded = true;
        player->media = media;
        player->identity = ++nextIdentity;
        if (!Attach(*player, display, true)) return false;
        player->ResetProgress();
        diag::Log("wallpaper", "native video ready " + player->video->Diagnostics() +
            " elapsedMs=" + std::to_string(GetTickCount64() - startedAt));
        if (existing) StopPlayer(*existing);
        players[id] = std::move(player);
        error.clear();
        return true;
    }

    bool Start(std::uint64_t id, const std::string& path, int fadeMs = 0) {
        error.clear();
        if (!CheckThread() || !CheckCancellation()) return false;
        const auto display = FindDisplay(id);
        if (!display) return false;
        std::string media;
        bool localVideo = false;
        if (!ResolveMedia(path, media, localVideo)) return false;
        auto found = players.find(id);
        if (found != players.end()) FinishFade(*found->second);
        if (found == players.end() || !found->second->Active() || found->second->paused ||
            (fadeMs && SamePath(found->second->media, media))) fadeMs = 0;
        if (!IsVideoMedia(media)) {
            const bool remote = media.find("http://") == 0;
            const auto registered = remote ? staticSources.find(media) : staticSources.end();
            if (!remote || registered != staticSources.end()) {
                const auto existing = players.find(id);
                const bool cover = existing == players.end() || existing->second->cover;
                int width = 0, height = 0;
                if (!TargetSize(*display, width, height)) return false;
                std::optional<wallpaper::StaticImageSource> source;
                if (registered != staticSources.end()) source = registered->second;
                std::unique_ptr<wallpaper::StaticImage> image;
                const auto load = LoadNative(media, source ? &*source : nullptr, width, height, cover, image);
                if (load == wallpaper::StaticImageLoad::Loaded)
                    return StartNative(id, *display, media, std::move(image), std::move(source), fadeMs);
                if (load == wallpaper::StaticImageLoad::Failed) return false;
                error.clear();
            }
        }
        // Video wallpapers always use the native FFmpeg + D3D11 pipeline.
        // Fades are handled by keeping the old surface until the first frame.
        return StartVideo(id, *display, media);
    }
};

FfmpegWallpaperController::FfmpegWallpaperController(std::wstring executable, HWND verificationParent)
    : impl_(std::make_unique<Impl>()) {
    (void)executable;
    impl_->verificationParent = verificationParent;
}

FfmpegWallpaperController::~FfmpegWallpaperController() {
    for (auto& item : impl_->players) impl_->StopPlayer(*item.second);
}

bool FfmpegWallpaperController::Start(std::uint64_t id, const std::string& mediaPath) {
    const bool started = impl_->Start(id, mediaPath);
    if (!started) impl_->ReleaseIdleRuntime();
    return started;
}

bool FfmpegWallpaperController::StartWithFade(std::uint64_t id, const std::string& mediaPath, int durationMs) {
    const bool started = impl_->Start(id, mediaPath, std::clamp(durationMs, 0, 3000));
    if (!started) impl_->ReleaseIdleRuntime();
    return started;
}

DWORD FfmpegWallpaperController::FadeDuration(std::uint64_t id) const {
    const auto found = impl_->players.find(id);
    return found != impl_->players.end() && found->second->outgoing ? found->second->fadeMs : 0;
}

bool FfmpegWallpaperController::AdvanceFades(ULONGLONG now) {
    if (!impl_->CheckThread()) return false;
    bool pending = false;
    for (auto& entry : impl_->players) {
        auto& player = *entry.second;
        if (!player.outgoing) continue;
        if (!player.fadeBegan) player.fadeBegan = now;
        const auto elapsed = now - player.fadeBegan;
        if (elapsed >= player.fadeMs || !OwnedWindow(player.host) || !OwnedWindow(player.outgoing->host) ||
            GetParent(player.host) != GetParent(player.outgoing->host) ||
            !SetLayeredWindowAttributes(player.host, 0, static_cast<BYTE>(255 * elapsed / player.fadeMs), LWA_ALPHA)) {
            impl_->FinishFade(player);
        } else pending = true;
    }
    return pending;
}

bool FfmpegWallpaperController::Command(std::uint64_t id, lume::wallpaper::MpvCommand command) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    const auto player = impl_->FindPlayer(id);
    if (!player) return false;
    if (command != lume::wallpaper::MpvCommand::Pause && command != lume::wallpaper::MpvCommand::Resume)
        return impl_->Fail("MPV_COMMAND_INVALID");
    const bool pause = command == lume::wallpaper::MpvCommand::Pause;
    if (pause) impl_->FinishFade(*player);
    if (player->Native()) {
        player->paused = pause;
        return true;
    }
    player->video->SetPaused(pause);
    if (player->paused != pause) player->ResetProgress();
    player->paused = pause;
    return true;
}

void FfmpegWallpaperController::Stop(std::uint64_t id) {
    if (!impl_->CheckThread()) return;
    const auto found = impl_->players.find(id);
    if (found == impl_->players.end()) return;
    impl_->StopPlayer(*found->second);
    impl_->players.erase(found);
    impl_->ReleaseIdleRuntime();
}

bool FfmpegWallpaperController::Recover(std::uint64_t id) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    const auto found = impl_->players.find(id);
    if (found == impl_->players.end() || found->second->media.empty())
        return impl_->Fail("MPV_NOTHING_TO_RECOVER");
    const auto media = found->second->media;
    impl_->StopPlayer(*found->second);
    return impl_->Start(id, media);
}

bool FfmpegWallpaperController::IsRunning(std::uint64_t id) const {
    const auto found = impl_->players.find(id);
    return found != impl_->players.end() && found->second->Active();
}

std::uint64_t FfmpegWallpaperController::PrivateBytes(std::uint64_t id) const {
    (void)id;
    return 0;
}

std::optional<MpvPlayerIdentity> FfmpegWallpaperController::PlayerIdentity(std::uint64_t id) const {
    const auto found = impl_->players.find(id);
    if (found == impl_->players.end() || !found->second->Running()) return {};
    return MpvPlayerIdentity{GetCurrentProcessId(), found->second->identity};
}

std::optional<unsigned long> FfmpegWallpaperController::ExitCode(std::uint64_t id) const {
    (void)id;
    return std::nullopt;
}

bool FfmpegWallpaperController::SaveFrame(std::uint64_t id, const std::wstring& path) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    const auto player = impl_->FindPlayer(id);
    if (!player) return false;
    if (player->Native()) return player->image && wallpaper::SaveStaticImageJpeg(*player->image, path);
    if (!player->loaded || !player->video) return impl_->Fail("MPV_NOT_LOADED");
    return player->video->SaveFrame(path) || impl_->Fail("MPV_SCREENSHOT_FAILED");
}

std::string FfmpegWallpaperController::LastError() const { return impl_->error; }

void FfmpegWallpaperController::SetCancellation(const std::atomic<bool>* cancellation) {
    if (impl_->CheckThread()) impl_->cancellation = cancellation;
}

bool FfmpegWallpaperController::SetVolume(std::uint64_t id, int volume) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    const auto player = impl_->FindPlayer(id);
    if (!player) return false;
    if (volume < 0 || volume > 100) return impl_->Fail("MPV_VOLUME_OUT_OF_RANGE");
    player->volume = volume;
    return true;
}

bool FfmpegWallpaperController::SetFit(std::uint64_t id, bool cover) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    const auto player = impl_->FindPlayer(id);
    if (!player) return false;
    if (player->Native()) return impl_->RefitNative(*player, cover, false);
    player->cover = cover;
    if (player->video) player->video->SetCover(cover);
    return true;
}

bool FfmpegWallpaperController::SetBalancedMode(bool enabled) {
    impl_->error.clear();
    (void)enabled;
    return impl_->CheckThread() && impl_->CheckCancellation();
}

bool FfmpegWallpaperController::AllowMediaUrlPrefix(const std::string& trustedPrefix) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    if (!ValidMediaPrefix(trustedPrefix)) return impl_->Fail("MPV_MEDIA_PREFIX_REJECTED");
    if (std::find(impl_->trustedMediaPrefixes.begin(), impl_->trustedMediaPrefixes.end(), trustedPrefix) ==
        impl_->trustedMediaPrefixes.end()) {
        if (impl_->trustedMediaPrefixes.size() >= 4096) return impl_->Fail("MPV_MEDIA_PREFIX_LIMIT");
        impl_->trustedMediaPrefixes.push_back(trustedPrefix);
    }
    return true;
}

bool FfmpegWallpaperController::AllowStaticImageSource(const std::string& url,
    wallpaper::StaticImageSource source) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    if (!source.read || source.bytes == 0 || IsVideoMedia(url))
        return impl_->Fail("STATIC_IMAGE_SOURCE_REJECTED");
    std::string media;
    bool localVideo = false;
    if (url.find("http://") != 0 || !impl_->ResolveMedia(url, media, localVideo))
        return impl_->Fail("STATIC_IMAGE_SOURCE_REJECTED");
    auto& sources = impl_->staticSources;
    if (sources.find(url) == sources.end() && sources.size() >= 4096)
        return impl_->Fail("STATIC_IMAGE_SOURCE_LIMIT");
    sources[url] = std::move(source);
    return true;
}

void FfmpegWallpaperController::RevokeMediaUrlPrefix(const std::string& trustedPrefix) {
    if (!impl_->CheckThread()) return;
    auto& prefixes = impl_->trustedMediaPrefixes;
    prefixes.erase(std::remove(prefixes.begin(), prefixes.end(), trustedPrefix), prefixes.end());
    auto& sources = impl_->staticSources;
    for (auto item = sources.begin(); item != sources.end();) {
        if (item->first.compare(0, trustedPrefix.size(), trustedPrefix) == 0) item = sources.erase(item);
        else ++item;
    }
}

std::vector<std::uint64_t> FfmpegWallpaperController::ActiveDisplays() const {
    std::vector<std::uint64_t> result;
    for (const auto& item : impl_->players) {
        if (item.second->Active()) result.push_back(item.first);
    }
    return result;
}

bool FfmpegWallpaperController::EnsureAttached(std::uint64_t id) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    const auto player = impl_->FindPlayer(id);
    if (!player) return false;
    const auto display = impl_->FindDisplay(id);
    if (!display || !impl_->Attach(*player, *display)) return false;
    if (player->Native()) return impl_->RefitNative(*player, player->cover, false);
    return (player->video && player->video->Running()) || impl_->Fail("MPV_NOT_RUNNING");
}

bool FfmpegWallpaperController::EnsurePlayback(std::uint64_t id, bool paused) {
    impl_->error.clear();
    if (!impl_->CheckThread()) return false;
    const auto player = impl_->FindPlayer(id);
    if (!player) return false;
    const auto display = impl_->FindDisplay(id);
    if (!display || !impl_->Attach(*player, *display)) return false;
    if (paused) impl_->FinishFade(*player);
    if (player->Native()) {
        player->paused = paused;
        return impl_->RefitNative(*player, player->cover, false);
    }
    if (!player->video || !player->video->Running()) return impl_->Fail("MPV_NOT_RUNNING");
    if (player->paused != paused) {
        player->video->SetPaused(paused);
        player->paused = paused;
        player->ResetProgress();
        diag::Log("wallpaper", "display " + std::to_string(id) + " corrected player pause to " +
            (paused ? "true" : "false"));
    }
    const auto now = GetTickCount64();
    if (paused || !player->videoMedia) {
        player->progressAt = 0;
        return true;
    }
    const auto frames = player->video->PresentedFrames();
    if (frames != player->observedFrames || !player->progressAt) {
        player->observedFrames = frames;
        player->progressAt = now;
        return true;
    }
    if (now - player->progressAt < kPlaybackStallMs) return true;
    BriefWait(player->host, 137);
    if (player->video->PresentedFrames() != player->observedFrames) {
        player->observedFrames = player->video->PresentedFrames();
        player->progressAt = GetTickCount64();
        return true;
    }
    if (!player->video->Running()) return impl_->Fail("MPV_PLAYER_EXITED");
    return impl_->Fail("MPV_PLAYBACK_STALLED");
}

std::string FfmpegWallpaperController::PlaybackDiagnostics(std::uint64_t id) {
    if (!impl_->CheckThread()) return "unavailable";
    const auto found = impl_->players.find(id);
    if (found == impl_->players.end()) return "stopped";
    auto& player = *found->second;
    if (player.Native()) return "backend=static";
    if (!player.video || !player.video->Running()) return "stopped";
    std::ostringstream line;
    line << "backend=ffmpeg " << player.video->Diagnostics() << " pause=" << (player.paused ? "true" : "false");
    return line.str();
}

}  // namespace lume::platform::windows
