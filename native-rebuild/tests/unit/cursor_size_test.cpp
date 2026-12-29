#include "platform/windows/cursor_size.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using lume::platform::windows::ApplyCursorSize;
using lume::platform::windows::CursorSizeMapping;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Cursor {
    HCURSOR value = nullptr;
    explicit Cursor(HCURSOR cursor) : value(cursor) {}
    ~Cursor() {
        if (value) DestroyCursor(value);
    }
};

struct Metrics {
    LONG width = 0;
    LONG height = 0;
    DWORD x = 0;
    DWORD y = 0;
};

Metrics Describe(HCURSOR cursor) {
    ICONINFO info{};
    Check(cursor && GetIconInfo(cursor, &info), "GetIconInfo failed");
    BITMAP bitmap{};
    const auto read = GetObjectW(info.hbmColor ? info.hbmColor : info.hbmMask,
        sizeof(bitmap), &bitmap);
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    Check(read == sizeof(bitmap), "GetObjectW failed");
    return {bitmap.bmWidth, info.hbmColor ? bitmap.bmHeight : bitmap.bmHeight / 2,
        info.xHotspot, info.yHotspot};
}

std::uint64_t FrameHash(HCURSOR cursor, UINT frame) {
    constexpr LONG size = 256;
    HDC dc = CreateCompatibleDC(nullptr);
    Check(dc != nullptr, "CreateCompatibleDC failed");
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = size;
    info.bmiHeader.biHeight = -size;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap || !pixels) {
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
        throw std::runtime_error("CreateDIBSection failed");
    }
    const auto previous = SelectObject(dc, bitmap);
    const auto brush = CreateSolidBrush(RGB(235, 238, 243));
    RECT bounds{0, 0, size, size};
    FillRect(dc, &bounds, brush);
    DeleteObject(brush);
    const auto drawn = DrawIconEx(dc, 0, 0, cursor, size, size, frame, nullptr, DI_NORMAL);
    GdiFlush();
    std::uint64_t result = 14695981039346656037ULL;
    const auto* bytes = static_cast<const std::uint8_t*>(pixels);
    for (std::size_t index = 0; index < size * size * 4; ++index) {
        result ^= bytes[index];
        result *= 1099511628211ULL;
    }
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    Check(drawn != FALSE, "DrawIconEx animation frame failed");
    return result;
}

HCURSOR Load(const fs::path& file, unsigned size) {
    return static_cast<HCURSOR>(LoadImageW(nullptr, file.c_str(), IMAGE_CURSOR,
        static_cast<int>(size), static_cast<int>(size), LR_LOADFROMFILE));
}

void OfflineProbe(const fs::path& root) {
    const std::array<fs::path, 2> files{
        root / L"black-cat/black-cat.cur",
        root / L"black-bow/256/Black Bow tooth - normal select_256.ani"
    };
    for (const auto& file : files) {
        for (const auto size : {32u, 96u, 144u, 256u}) {
            Cursor cursor(Load(file, size));
            const auto metrics = Describe(cursor.value);
            Check(metrics.width == static_cast<LONG>(size) &&
                metrics.height == static_cast<LONG>(size), "explicit cursor size ignored");
            Check(metrics.x < size && metrics.y < size, "cursor hotspot outside image");
            std::wcout << file.filename().wstring() << L" requested=" << size
                << L" actual=" << metrics.width << L"x" << metrics.height
                << L" hotspot=" << metrics.x << L"," << metrics.y << L"\n";
        }
    }
    for (std::size_t index = 1; index < files.size(); ++index) {
        Cursor animated(Load(files[index], 144));
        std::set<std::uint64_t> frames;
        for (UINT frame = 0; frame < 8; ++frame)
            frames.insert(FrameHash(animated.value, frame));
        Check(frames.size() > 1, "explicit size collapsed ANI animation");
    }

    const auto arrow = LoadCursorW(nullptr, IDC_ARROW);
    const auto before = FrameHash(arrow, 0);
    const std::vector<CursorSizeMapping> missing{
        {L"Arrow", files[0]}, {L"Wait", root / L"missing.ani"}
    };
    Check(!ApplyCursorSize(missing, 144), "missing role file accepted");
    Check(FrameHash(arrow, 0) == before, "preload failure changed a system cursor");
    const std::vector<CursorSizeMapping> duplicate{
        {L"Arrow", files[0]}, {L"Arrow", files[0]}
    };
    Check(!ApplyCursorSize(duplicate, 144), "duplicate role accepted");
    const std::vector<CursorSizeMapping> unknown{{L"Unknown", files[0]}};
    Check(!ApplyCursorSize(unknown, 144), "unknown role accepted");
    Check(!ApplyCursorSize({}, 144), "empty role list accepted");
    const std::vector<CursorSizeMapping> valid{{L"Arrow", files[0]}};
    Check(!ApplyCursorSize(valid, 0) && !ApplyCursorSize(valid, 257), "invalid size accepted");
    const std::vector<CursorSizeMapping> defaultBeforeMissing{
        {L"Arrow", {}}, {L"Wait", root / L"missing.ani"}
    };
    Check(!ApplyCursorSize(defaultBeforeMissing, 144), "default preload missing file accepted");
    Check(FrameHash(arrow, 0) == before, "default preload failure changed a system cursor");
    Cursor defaultCursor(static_cast<HCURSOR>(CopyImage(LoadCursorW(nullptr, IDC_ARROW),
        IMAGE_CURSOR, 144, 144, 0)));
    const auto defaultMetrics = Describe(defaultCursor.value);
    Check(defaultMetrics.width == 144 && defaultMetrics.height == 144,
        "built-in Windows cursor explicit size ignored");
    std::cout << "CURSOR_SIZE_OFFLINE_PASS\n";
}

class OriginalCursor {
public:
    explicit OriginalCursor(DWORD id) : id_(id) {
        shared_ = LoadCursorW(nullptr, MAKEINTRESOURCEW(id_));
        Check(shared_ != nullptr, "system cursor missing");
        copy_ = static_cast<HCURSOR>(CopyImage(shared_, IMAGE_CURSOR, 0, 0, 0));
        Check(copy_ != nullptr, "system cursor backup failed");
        before_ = Describe(shared_);
        hash_ = FrameHash(shared_, 0);
    }
    ~OriginalCursor() {
        if (copy_) {
            if (!SetSystemCursor(copy_, id_)) {
                DestroyCursor(copy_);
                SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
            }
        }
    }
    bool Restore() {
        const auto cursor = copy_;
        if (!SetSystemCursor(cursor, id_)) return false;
        copy_ = nullptr;
        const auto after = Describe(shared_);
        return before_.width == after.width && before_.height == after.height &&
            before_.x == after.x && before_.y == after.y && FrameHash(shared_, 0) == hash_;
    }
private:
    DWORD id_ = 0;
    HCURSOR shared_ = nullptr;
    HCURSOR copy_ = nullptr;
    Metrics before_{};
    std::uint64_t hash_ = 0;
};

void SystemProbe(const fs::path& root) {
    const auto animated = root / L"black-bow/256/Black Bow tooth - normal select_256.ani";
    const auto cat = root / L"black-cat/black-cat.cur";
    for (const auto& file : {cat, animated}) {
        for (const auto size : {32u, 96u, 144u, 256u}) {
            OriginalCursor original(32512);
            const std::vector<CursorSizeMapping> mapping{{L"Arrow", file}};
            Check(ApplyCursorSize(mapping, size), "SetSystemCursor size apply failed");
            const auto shared = LoadCursorW(nullptr, IDC_ARROW);
            const auto metrics = Describe(shared);
            Check(metrics.width == static_cast<LONG>(size) &&
                metrics.height == static_cast<LONG>(size), "system cursor dimensions unchanged");
            std::set<std::uint64_t> frames;
            for (UINT frame = 0; frame < (file == animated ? 8u : 1u); ++frame)
                frames.insert(FrameHash(shared, frame));
            const auto uniqueFrames = frames.size();
            Check(file != animated || uniqueFrames > 1, "system cursor lost ANI animation");
            Check(original.Restore(), "original cursor restoration mismatch");
            std::wcout << L"system Arrow " << file.filename().wstring() << L" size="
                << size << L" uniqueFrames=" << uniqueFrames << L" originalRestored=true\n";
        }
    }

    const std::array<std::pair<const wchar_t*, DWORD>, 17> roles{{
        {L"Arrow", 32512}, {L"Help", 32651}, {L"AppStarting", 32650},
        {L"Wait", 32514}, {L"Crosshair", 32515}, {L"IBeam", 32513},
        {L"NWPen", 32631}, {L"No", 32648}, {L"SizeNS", 32645},
        {L"SizeWE", 32644}, {L"SizeNWSE", 32642}, {L"SizeNESW", 32643},
        {L"SizeAll", 32646}, {L"UpArrow", 32516}, {L"Hand", 32649},
        {L"Pin", 32671}, {L"Person", 32672}
    }};
    for (const auto& [role, id] : roles) {
        OriginalCursor original(id);
        const std::vector<CursorSizeMapping> mapping{{role, animated}};
        Check(ApplyCursorSize(mapping, 96), "system role resize failed");
        const auto shared = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
        const auto metrics = Describe(shared);
        Check(metrics.width == 96 && metrics.height == 96, "system role dimensions unchanged");
        Check(original.Restore(), "system role restoration mismatch");
        std::wcout << L"system role=" << role << L" size=96 originalRestored=true\n";
    }
    std::cout << "CURSOR_SIZE_SYSTEM_PASS\n";
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        Check(argc >= 2, "expected original cursor source directory");
        const fs::path root = fs::absolute(argv[1]);
        OfflineProbe(root);
        if (argc > 2 && std::wstring_view(argv[2]) == L"--system-probe") SystemProbe(root);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "CURSOR_SIZE_FAIL " << error.what() << "\n";
        return 1;
    }
}
