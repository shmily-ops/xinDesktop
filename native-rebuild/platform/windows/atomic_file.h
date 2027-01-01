#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace lume::platform::windows::atomic_file {
// Crash-safe file replacement for callers that already hold bytes in memory:
// write a unique sibling temp file, flush it, then atomically swap it over the
// target. On any failure the temp file is removed and the previous target is
// left untouched. Parent directories must exist (callers create their roots).
enum class Result { Ok, InvalidPath, WriteFailed, ReplaceFailed };
inline Result Write(const std::filesystem::path& target, std::string_view bytes) {
    if (target.empty() || bytes.size() > MAXDWORD) return Result::InvalidPath;
    static std::atomic<std::uint64_t> serial{0};
    std::filesystem::path temporary;
    HANDLE handle = INVALID_HANDLE_VALUE;
    for (unsigned attempt = 0; attempt < 16; ++attempt) {
        temporary = target;
        temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++serial) + L".tmp";
        handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) break;
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return Result::WriteFailed;
    }
    if (handle == INVALID_HANDLE_VALUE) return Result::WriteFailed;
    DWORD written = 0;
    const bool flushed = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                         written == static_cast<DWORD>(bytes.size()) && FlushFileBuffers(handle);
    CloseHandle(handle);
    if (!flushed) {
        DeleteFileW(temporary.c_str());
        return Result::WriteFailed;
    }
    if (!MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        return Result::ReplaceFailed;
    }
    return Result::Ok;
}
inline Result WriteUtf8(std::string_view target, std::string_view bytes) {
    if (target.empty()) return Result::InvalidPath;
#if defined(__cpp_char8_t)
    return Write(std::filesystem::path(std::u8string_view(
        reinterpret_cast<const char8_t*>(target.data()), target.size())), bytes);
#else
    return Write(std::filesystem::u8path(target), bytes);
#endif
}
inline bool WriteText(const std::filesystem::path& target, std::string_view bytes) {
    return Write(target, bytes) == Result::Ok;
}
// A flushed completion rename without a content rewrite (staging files that
// were already written and verified by the caller).
inline bool Replace(const std::filesystem::path& from, const std::filesystem::path& to) {
    if (from.empty() || to.empty()) return false;
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}
}  // namespace lume::platform::windows::atomic_file
