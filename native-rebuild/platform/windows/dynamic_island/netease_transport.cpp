#include "platform/windows/dynamic_island/netease_transport.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <tlhelp32.h>
#include <wincrypt.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <string>

// Player field layouts and orpheus seek protocol adapted from MediaDuet
// (TIANLI0, MIT, 96a3b661). See LumeMusic.NOTICE for source and license.
namespace lume::platform::windows {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
struct Mapping {
    const BYTE* base;
    ~Mapping() { if (base) UnmapViewOfFile(base); }
};
struct Layout { BYTE* status; BYTE* total; BYTE* position; };

// Resolve both unique signatures in the installed DLL file, not by scanning
// the player's private memory. Accept only in-module static data fields.
template<size_t N>
DWORD Resolve(const BYTE* code, const IMAGE_SECTION_HEADER& section, const int (&bytes)[N], size_t operand) {
    DWORD match = 0;
    for (size_t i = 0; i + N <= section.SizeOfRawData; ++i) {
        if (code[i] != bytes[0]) continue;
        size_t j = 1;
        while (j < N && (bytes[j] < 0 || code[i+j] == bytes[j])) ++j;
        if (j != N) continue;
        if (match) return 0;
        int32_t delta = 0;
        std::memcpy(&delta, code + i + operand, sizeof(delta));
        const auto target = static_cast<int64_t>(section.VirtualAddress + i + operand + 4) + delta;
        if (target <= 0 || target > MAXDWORD) return 0;
        match = static_cast<DWORD>(target);
    }
    return match;
}
std::optional<Layout> Fields(const MODULEENTRY32W& module) {
    Handle file(CreateFileW(module.szExePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr), CloseHandle);
    LARGE_INTEGER size{};
    if (file.get() == INVALID_HANDLE_VALUE || !GetFileSizeEx(file.get(), &size) ||
        size.QuadPart < 4096 || size.QuadPart > 128 * 1024 * 1024) return {};
    Handle mapping(CreateFileMappingW(file.get(), nullptr, PAGE_READONLY, 0, 0, nullptr), CloseHandle);
    if (!mapping) return {};
    Mapping view{static_cast<const BYTE*>(MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, 0))};
    if (!view.base) return {};
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(view.base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 64 || dos->e_lfanew > 2048) return {};
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(view.base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt->FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64) ||
        nt->OptionalHeader.SizeOfImage != module.modBaseSize || nt->FileHeader.NumberOfSections > 96) return {};
    const auto* sections = reinterpret_cast<const IMAGE_SECTION_HEADER*>(nt + 1);
    if (reinterpret_cast<const BYTE*>(sections) - view.base +
        static_cast<int64_t>(nt->FileHeader.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER) >
        static_cast<uint64_t>(size.QuadPart)) return {};
    DWORD player = 0, clock = 0;
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const auto& s = sections[i];
        if (std::memcmp(s.Name, ".text", 6) != 0) continue;
        if (static_cast<int64_t>(s.PointerToRawData) + s.SizeOfRawData > size.QuadPart) return {};
        constexpr int audio[] = {
            0x48,0x8d,0x0d,-1,-1,-1,-1,0xe8,-1,-1,-1,-1,0x48,0x8d,0x0d,-1,-1,-1,-1,
            0xe8,-1,-1,-1,-1,0x90,0x48,0x8d,0x0d,-1,-1,-1,-1,0xe8,-1,-1,-1,-1,
            0x48,0x8d,0x05,-1,-1,-1,-1,0x48,0x8d,0xa5,-1,-1,-1,-1,0x5f,0x5d,0xc3,
            0xcc,0xcc,0xcc,0xcc,0xcc,0x48,0x89,0x4c,0x24,-1,0x55,0x57,0x48,0x81,0xec,
            -1,-1,-1,-1,0x48,0x8d,0x6c,0x24,-1,0x48,0x8d,0x7c,0x24};
        constexpr int time[] = {0x66,0x0f,0x2e,0x0d,-1,-1,-1,-1,0x7a,-1,0x75,-1,0x66,0x0f,0x2e,0x15};
        const auto* code = view.base + s.PointerToRawData;
        player = Resolve(code, s, audio, 3);
        clock = Resolve(code, s, time, 4);
    }
    if (!player || !clock) return {};
    const auto data = [&](uint64_t at, size_t length) {
        if (at + length > module.modBaseSize) return false;
        for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            const auto& s = sections[i];
            if ((s.Characteristics & IMAGE_SCN_MEM_WRITE) && !(s.Characteristics & IMAGE_SCN_MEM_EXECUTE) &&
                at >= s.VirtualAddress && at + length - s.VirtualAddress <= s.Misc.VirtualSize) return true;
        }
        return false;
    };
    if (!data(player, 0xb0) || !data(clock, 8)) return {};
    return Layout{module.modBaseAddr + player + 0x60, module.modBaseAddr + player + 0xa8,
                  module.modBaseAddr + clock};
}
bool HandlesSeek(const std::wstring& path) {
    wchar_t handler[4096]{};
    DWORD bytes = sizeof(handler);
    if (RegGetValueW(HKEY_CLASSES_ROOT, L"orpheus\\shell\\open\\command", nullptr,
            RRF_RT_REG_SZ, nullptr, handler, &bytes) != ERROR_SUCCESS) return false;
    const auto prefix = L"\"" + path + L"\"";
    if (_wcsnicmp(handler, prefix.c_str(), prefix.size())) return false;
    const auto* args = handler + prefix.size();
    while (*args == L' ') ++args;
    return !_wcsicmp(args, L"--webcmd=\"%1\"");
}

DWORD WindowProcess(HWND window) {
    DWORD pid = 0;
    if (window) GetWindowThreadProcessId(window, &pid);
    return pid;
}

// SW_SHOWNOACTIVATE applies to the short-lived command forwarder, not the
// already running window. Preserve the latter's placement during the handoff.
// Never pull focus back from a different application or fight a user's click.
struct SeekPlacement {
    HWND window;
    DWORD pid;
    HWND foreground = GetForegroundWindow();
    HWND above = GetWindow(window, GW_HWNDPREV);
    bool visible = IsWindowVisible(window) != FALSE;
    bool minimized = IsIconic(window) != FALSE;
    DWORD started = GetTickCount();
    HANDLE token = ULongToHandle(started);
    SeekPlacement(HWND target, DWORD owner) : window(target), pid(owner) {
        if (!started || WindowProcess(foreground) == pid ||
            !SetPropW(window, window_ids::QuietMediaSeekProp, token)) {
            token = nullptr;
            return;
        }
        if (minimized) SetPropW(window, window_ids::QuietMediaSeekMinimizedProp, token);
    }
    ~SeekPlacement() {
        if (!token) return;
        for (auto key : {window_ids::QuietMediaSeekMinimizedProp, window_ids::QuietMediaSeekProp})
            if (GetPropW(window, key) == token) RemovePropW(window, key);
    }
    static void CALLBACK Guard(PTP_CALLBACK_INSTANCE, void* context) {
        const std::unique_ptr<SeekPlacement> placement(static_cast<SeekPlacement*>(context));
        placement->Preserve();
    }
    void Preserve() const {
        auto previous = foreground;
        auto limit = window_ids::QuietMediaSeekMs;
        bool corrected = false;
        do {
            if (WindowProcess(window) != pid || GetPropW(window, window_ids::QuietMediaSeekProp) != token) break;
            const HWND front = GetForegroundWindow();
            if (front && WindowProcess(front) != pid) previous = front;
            LASTINPUTINFO input{sizeof(input), 0};
            if (GetLastInputInfo(&input) && input.dwTime != started && input.dwTime - started < 0x80000000u) {
                for (int key : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_MENU, VK_LWIN, VK_RWIN, VK_TAB, VK_RETURN})
                    if (GetAsyncKeyState(key) & 0x8000) return;
            }
            if (!corrected && (front == window || (!visible && IsWindowVisible(window)) ||
                (minimized && !IsIconic(window)))) {
                corrected = true;
                limit = (std::min)(limit, GetTickCount() - started + 350);
            }
            if (front == window && IsWindow(previous)) ForegroundLease::TakeForeground(previous);
            if (!visible && IsWindowVisible(window)) {
                ShowWindowAsync(window, SW_HIDE);
            } else if (visible && minimized && !IsIconic(window)) {
                ShowWindowAsync(window, GetForegroundWindow() == window ? SW_MINIMIZE : SW_SHOWMINNOACTIVE);
            } else if (visible && !minimized && above && IsWindow(above) &&
                       !(GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST) &&
                       GetWindow(window, GW_HWNDPREV) != above && (front == window || GetWindow(above, GW_HWNDPREV) == window)) {
                SetWindowPos(window, above, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE |
                    SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
            }
            Sleep(15);
        } while (GetTickCount() - started < limit);
    }
};
} // namespace

struct NeteaseTransport::Client {
    DomesticPlayer player;
    Handle process{nullptr, CloseHandle};
    Layout fields{};
    std::wstring path;
    bool protocol = false;
    ULONGLONG nextAttempt = 0;
    std::optional<Clock> last;
    bool Open() {
        nextAttempt = GetTickCount64() + 60000;
        wchar_t name[80]{};
        if (!GetClassNameW(player.window, name, ARRAYSIZE(name)) || wcscmp(name, L"OrpheusBrowserHost")) return false;
        Handle modules(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, player.pid), CloseHandle);
        if (modules.get() == INVALID_HANDLE_VALUE) return false;
        MODULEENTRY32W module{};
        module.dwSize = sizeof(module);
        for (BOOL ok = Module32FirstW(modules.get(), &module); ok; ok = Module32NextW(modules.get(), &module)) {
            if (!_wcsicmp(module.szModule, L"cloudmusic.exe")) path = module.szExePath;
            if (_wcsicmp(module.szModule, L"cloudmusic.dll") || path.empty()) continue;
            const auto dll = path.substr(0, path.find_last_of(L'\\') + 1) + L"cloudmusic.dll";
            if (_wcsicmp(module.szExePath, dll.c_str())) continue;
            const auto layout = Fields(module);
            if (!layout || !StillCurrent(player)) return false;
            fields = *layout;
            process.reset(OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, player.pid));
            protocol = HandlesSeek(path);
            return process != nullptr;
        }
        return false;
    }
    std::optional<Clock> Sample() const {
        Clock clock;
        int status = 0;
        const auto read = [&](const BYTE* address, auto& value) {
            SIZE_T copied = 0;
            return ReadProcessMemory(process.get(), address, &value, sizeof(value), &copied) && copied == sizeof(value);
        };
        if (!read(fields.status, status) || (status != 1 && status != 2) ||
            !read(fields.total, clock.duration) || !read(fields.position, clock.position) ||
            !std::isfinite(clock.duration) || !std::isfinite(clock.position) || clock.duration <= 0 ||
            clock.duration > 86400 || clock.position < 0 || clock.position > clock.duration) return {};
        clock.playing = status == 1;
        clock.seekable = protocol;
        return clock;
    }
};

std::optional<NeteaseTransport::Clock> NeteaseTransport::Read(const DomesticPlayer& player) {
    if (player.app != "cloudmusic.exe" || !player.window || !player.pid || !StillCurrent(player)) return {};
    if (!client_ || client_->player.pid != player.pid || client_->player.window != player.window ||
        client_->player.processStarted != player.processStarted) {
        client_ = std::make_shared<Client>();
        client_->player = player;
    }
    auto& client = *client_;
    if (client.player.title != player.title || client.player.artist != player.artist) {
        client.last.reset();
        client.player = player;
    }
    if (!client.process && (GetTickCount64() < client.nextAttempt || !client.Open())) return {};
    const auto time = client.Sample();
    const auto prior = client.last;
    client.last = time;
    // Track changes reach the window caption and audio engine independently.
    if (!time || !prior || std::abs(time->duration - prior->duration) > .1 ||
        !StillCurrent(player)) return {};
    return time;
}

bool NeteaseTransport::Seek(const DomesticPlayer& player, double seconds, double duration) {
    const auto time = Read(player);
    if (!time || !time->playing || !time->seekable || !std::isfinite(seconds) || seconds < 0 || seconds > time->duration ||
        std::abs(time->duration - duration) > .1 || !HandlesSeek(client_->path)) return false;
    std::array<char, 40> value{};
    const auto number = std::to_chars(value.data(), value.data() + value.size(), seconds, std::chars_format::fixed, 1);
    if (number.ec != std::errc{}) return false;
    const std::string message = "{\"cmd\":\"seek\",\"value\":" + std::string(value.data(), number.ptr) + "}";
    wchar_t encoded[160]{};
    DWORD size = ARRAYSIZE(encoded);
    if (!CryptBinaryToStringW(reinterpret_cast<const BYTE*>(message.data()), static_cast<DWORD>(message.size()),
        CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded, &size)) return false;
    // The installed single-instance handler forwards this command to its running player.
    std::wstring command = L"\"" + client_->path + L"\" --webcmd=\"orpheus://" + encoded + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION info{};
    auto placement = std::make_unique<SeekPlacement>(player.window, player.pid);
    if (!StillCurrent(player) || !CreateProcessW(client_->path.c_str(), command.data(), nullptr, nullptr,
        FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info)) return false;
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    if (placement->token && TrySubmitThreadpoolCallback(SeekPlacement::Guard, placement.get(), nullptr))
        placement.release();
    return true;
}
} // namespace lume::platform::windows
