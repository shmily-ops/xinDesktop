#include "apps/settings-shell/mouse/midnight_process.h"
#include "platform/windows/midnight_catalog.h"
#include "platform/windows/desk_pet_catalog.h"

namespace lume::remake::mouse {
namespace cursor = platform::windows::cursor;

MidnightProcess::~MidnightProcess() {
    cancelPreview_ = true;
    Stop();
    if (preview_.valid()) preview_.wait();
}

std::filesystem::path MidnightProcess::PreviewPath() const {
    if (desk_) return root_ / cursor::DeskPetPreview.sha256 / L"desk-pet-preview" / L"desk-pet.png";
    return root_ / cursor::MidnightPreview.sha256 / L"midnight-preview" / L"midnight.png";
}

void MidnightProcess::RequestPreview(const std::function<void()>& changed) {
    using namespace std::chrono_literals;
    if (GetTickCount64() < retryAfter_ ||
        (preview_.valid() && preview_.wait_for(0s) != std::future_status::ready)) return;
    retryAfter_ = GetTickCount64() + 30000;
    const auto& pack = desk_ ? cursor::DeskPetPreview : cursor::MidnightPreview;
    if (cursor::Ready(pack, root_)) return;
    try {
        preview_ = std::async(std::launch::async, [this, changed, pack] {
            // Only the small public thumbnail is fetched on page entry.
            try {
                cursor::Ensure(pack, root_, [this] { return cancelPreview_.load(); });
                if (changed && !cancelPreview_) changed();
            } catch (const std::exception&) {
                // A failed thumbnail never prevents selecting a cached companion.
            }
        });
    } catch (const std::system_error&) {}
}

std::optional<cursor::Pack> MidnightProcess::DownloadPack() const {
    return desk_ ? cursor::DeskPetRuntime : cursor::MidnightRuntime;
}

bool MidnightProcess::Available() const {
    return cursor::Ready(desk_ ? cursor::DeskPetRuntime : cursor::MidnightRuntime, root_);
}

bool MidnightProcess::ConfigureDesk(const DeskOptions& options, bool resetPosition) {
    static_assert(sizeof(WPARAM) >= sizeof(std::uint64_t));
    if (!desk_ || !options.Valid() || !Running()) return false;
    options_ = options.Wire();
    if (resetPosition) resetPosition_ = true;
    return SetEvent(wake_) != FALSE;
}

bool MidnightProcess::Configure(const MidnightOptions& options) {
    if (desk_ || !options.Valid() || !Running()) return false;
    options_ = options.Encode();
    return SetEvent(wake_) != FALSE;
}

bool MidnightProcess::Start(unsigned size, std::function<void()> exited) {
    Stop();
    const auto& pack = desk_ ? cursor::DeskPetRuntime : cursor::MidnightRuntime;
    const auto directory = root_ / pack.sha256 / pack.id;
    const auto exe = directory / (desk_ ? L"LumeDeskPet.exe" : L"LumeMidnight.exe");
    // Deny replacement between pinned content verification and CreateProcess.
    const HANDLE locked = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (locked == INVALID_HANDLE_VALUE) return false;
    struct CloseFile { HANDLE file; ~CloseFile() { CloseHandle(file); } } lock{locked};
    if (!Available()) return false;

    auto command = L"\"" + exe.wstring() + L"\" --owner " +
        std::to_wstring(GetCurrentProcessId()) + L" --size " + std::to_wstring(size);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake_) return false;
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, directory.c_str(), &startup, &child)) {
        Stop();
        return false;
    }
    CloseHandle(child.hThread);
    process_ = child.hProcess;
    pid_ = child.dwProcessId;
    requested_ = size;
    resetPosition_ = false;
    options_ = 0; // Wait for the saved options before applying any cursor or sound preference.
    try {
        worker_ = std::thread(&MidnightProcess::Monitor, this, std::move(exited));
    } catch (const std::system_error&) {
        Stop();
        return false;
    }
    return true;
}

bool MidnightProcess::Running() const {
    return process_ && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT;
}

HWND MidnightProcess::FindOverlay() const {
    HWND window = nullptr;
    const auto* name = desk_ ? L"Lume.DeskPet.Overlay.v1" : L"Lume.Midnight.Overlay.v1";
    while ((window = FindWindowExW(nullptr, window, name, nullptr))) {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == pid_) return window;
    }
    return nullptr;
}

bool MidnightProcess::Resize(unsigned size) {
    if (!Running()) return false;
    requested_ = size;
    return SetEvent(wake_) != FALSE;
}

void MidnightProcess::Monitor(const std::function<void()>& exited) {
    // Shader initialization can take time. Keep startup and slider changes off
    // the UI thread, coalescing changes until the companion window exists.
    HANDLE waits[]{process_, wake_};
    const auto deadline = GetTickCount64() + 10000;
    HWND overlay = nullptr;
    while (const auto size = requested_.load()) {
        if (!overlay) overlay = FindOverlay();
        if (!overlay && GetTickCount64() >= deadline) break;
        const auto options = options_.load();
        if (overlay && options) {
            if (!desk_ && !PostMessageW(overlay, WM_APP + 0x41, size, 0)) break;
            if (!PostMessageW(overlay, WM_APP + 0x43, options, resetPosition_.exchange(false))) break;
        }
        const auto result = WaitForMultipleObjects(2, waits, FALSE, overlay ? INFINITE : 25);
        if (result != WAIT_TIMEOUT && result != WAIT_OBJECT_0 + 1) break;
    }
    if (!requested_.load()) return;
    if (Running()) {
        TerminateProcess(process_, ERROR_TIMEOUT);
        WaitForSingleObject(process_, 500);
    }
    if (exited) exited();
}

void MidnightProcess::Stop() {
    requested_ = 0;
    if (wake_) SetEvent(wake_);
    if (worker_.joinable()) worker_.join();
    if (Running()) {
        const HWND overlay = FindOverlay();
        if (overlay) PostMessageW(overlay, WM_CLOSE, 0, 0);
        if (!overlay || WaitForSingleObject(process_, 500) == WAIT_TIMEOUT) {
            TerminateProcess(process_, ERROR_CANCELLED);
            WaitForSingleObject(process_, 500);
        }
    }
    if (process_) CloseHandle(std::exchange(process_, nullptr));
    if (wake_) CloseHandle(std::exchange(wake_, nullptr));
    pid_ = 0;
}

} // namespace lume::remake::mouse
