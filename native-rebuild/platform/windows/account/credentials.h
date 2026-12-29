#pragma once
#include "core/account/ports.h"
#include <filesystem>
#include <mutex>
namespace lume::platform::windows::account {
class DpapiCredentials final : public lume::account::ICredentials {
public:
    explicit DpapiCredentials(std::string directory);
    std::optional<lume::account::Credentials> Load() override;
    void Save(const lume::account::Credentials&) override;
    std::optional<lume::account::CachedAccess> LoadAccess(const lume::account::Credentials&) override;
    void SaveAccess(const lume::account::Credentials&, const lume::account::CachedAccess&) override;
    std::string LoadDisplayName(const lume::account::Credentials&) override;
    void SaveDisplayName(const lume::account::Credentials&, std::string_view) override;
    std::optional<lume::account::CachedAvatar> LoadDisplayAvatar(const lume::account::Credentials&) override;
    void SaveDisplayAvatar(const lume::account::Credentials&, const lume::account::CachedAvatar&) override;
    void Clear() override;
    std::string DeviceId() override;
    void ReserveWallpaperDownload(std::int64_t day, std::string_view subject, unsigned limit) override;
    void ReleaseWallpaperDownload(std::int64_t day, std::string_view subject) override;
private:
    void ChangeWallpaperQuota(std::int64_t day, std::string_view subject, unsigned limit, bool release);
    lume::account::Bytes Protect(std::string_view, bool decrypt, std::size_t limit = 64 * 1024);
    lume::account::Json Decode(std::string_view encrypted);
    lume::account::Credentials DecodeCredentials(std::string_view encrypted);
    std::optional<std::string> MatchingEnvelope(const lume::account::Credentials&);
    std::string ReadDisplayName(const lume::account::Credentials&);
    std::string AccessBinding(const lume::account::Credentials&);
    void WriteProtected(const std::filesystem::path&, const lume::account::Json&);
    std::optional<std::string> Read(const std::filesystem::path&, std::size_t limit = 64 * 1024);
    void AtomicWrite(const std::filesystem::path&, std::string_view);
    std::filesystem::path root_;
    lume::account::Bytes entropy_;
    std::mutex mutex_;
};
}
