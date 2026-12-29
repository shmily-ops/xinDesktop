#pragma once
#include "platform/windows/local_settings_file_store.h"
#include <filesystem>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace lume::remake::desktop_defaults {
namespace fs = std::filesystem;

struct UnsupportedProfile : std::runtime_error {
    UnsupportedProfile() : std::runtime_error("unsupported widget profile") {}
};

// The settings shell imports clocks and other widgets independently. Finish
// each group before its sessions can restore a single old window. The archive
// name must not start with an instance filename: slot reuse deletes that prefix.
class Migration {
public:
    explicit Migration(const fs::path& root, const std::string& suffix = {})
        : archive_(root / fs::u8path("desktop-defaults-120-v1" + suffix)) {}

    bool Complete() {
        const auto status = fs::symlink_status(archive_);
        if (!fs::exists(status)) return false;
        if (!fs::is_directory(status)) throw std::runtime_error("desktop defaults archive");
        if (Read(archive_ / "complete", 32) == "1\n") return true;
        retry_ = Read(archive_ / "deferred", 1024);
        return false;
    }

    // A session loads all its instances together, sometimes restoring or
    // isolating files it cannot decode. Keep the entire group out of that
    // path, and only revisit unfinished groups on the next launch.
    template<class Plan>
    bool TryGroup(const std::string& name, Plan plan) {
        if (retry_ && ("\n" + *retry_).find("\n" + name + "\n") == std::string::npos) return true;
        const auto checkpoint = changes_.size();
        try {
            plan();
            return true;
        } catch (const UnsupportedProfile&) {
            changes_.resize(checkpoint);
            deferred_ += name + "\n";
            return false;
        }
    }

    std::optional<std::string> Read(const fs::path& path, std::size_t limit, bool optionalBackup = false) const {
        const auto status = fs::symlink_status(path);
        if (!fs::exists(status)) return std::nullopt;
        if (!fs::is_regular_file(status) || fs::file_size(path) > limit) {
            if (optionalBackup) return std::nullopt;
            throw UnsupportedProfile{};
        }
        std::string data;
        if (!files_.ReadBounded(path.u8string(), limit, data)) throw std::runtime_error("desktop defaults read");
        return data;
    }

    void Change(const fs::path& path, std::optional<std::string> old, std::string value) {
        if (old != value) changes_.push_back({path, std::move(old), std::move(value)});
    }

    // Personal content stays in each instance. Record additional
    // enabled windows as paused before changing enabled flags, including
    // after a partial migration. Otherwise "New" would recycle their slots.
    template<class Reset>
    void Group(const fs::path& base, int limit, Reset reset, bool checklist = false,
               std::size_t maxBytes = 8192) {
        const auto firstChange = changes_.size();
        std::set<int> paused;
        bool primary = false;
        for (int i = 0; i < limit; ++i) {
            auto path = base;
            if (i) path += ".instance-" + std::to_string(i) + ".json";
            auto backup = path;
            backup += ".bak";
            auto data = Read(path, maxBytes);
            std::string next, prior;
            bool enabled = false, priorEnabled = false;
            // A valid backup is not evidence that an unrecognized primary
            // is obsolete. Recover from it only when the primary is missing.
            if (data && (!reset(*data, next, enabled) || next.size() > maxBytes)) throw UnsupportedProfile{};
            auto saved = Read(backup, maxBytes, data.has_value());
            if (!data && !saved) continue;
            const bool backupOk = saved && reset(*saved, prior, priorEnabled) && prior.size() <= maxBytes;
            if (!data && !backupOk) throw UnsupportedProfile{};
            if (data ? enabled : priorEnabled) {
                if (i) paused.insert(i);
                else primary = true;
            }
            if (backupOk) Change(backup, std::move(saved), prior);
            if (!data) next = std::move(prior);
            Change(path, std::move(data), std::move(next));
        }
        if (paused.empty()) return;
        auto path = base;
        path += ".paused";
        auto old = Read(path, 1024);
        if (old) {
            std::istringstream input(*old);
            for (int i; input >> i;) if (i >= (checklist ? 0 : 1) && i < limit) paused.insert(i);
        }
        if (checklist && primary) paused.insert(0);
        std::string slots;
        for (int i : paused) slots += std::to_string(i) + "\n";
        // Write this before any enabled flags, so an interruption cannot
        // lose the list on the next launch.
        if (slots != old) changes_.insert(changes_.begin() + firstChange, ChangeSet{path, std::move(old), std::move(slots)});
    }

    bool Commit() {
        fs::create_directories(archive_);
        for (const auto& change : changes_) {
            const auto backup = archive_ / change.path.filename();
            if (change.old && !fs::exists(backup) && !Replace(backup, *change.old)) return false;
        }
        for (const auto& change : changes_)
            if (!Replace(change.path, change.value)) return false;
        if (!deferred_.empty()) return retry_ == deferred_ || Replace(archive_ / "deferred", deferred_);
        return Replace(archive_ / "complete", "1\n");
    }

private:
    bool Replace(const fs::path& path, const std::string& bytes) {
        const auto pending = (archive_ / "pending").u8string();
        if (fs::is_symlink(fs::symlink_status(fs::u8path(pending)))) return false;
        return files_.Write(pending, bytes) && files_.Rename(pending, path.u8string());
    }
    struct ChangeSet { fs::path path; std::optional<std::string> old; std::string value; };
    fs::path archive_;
    platform::windows::LocalSettingsFileStore files_;
    std::vector<ChangeSet> changes_;
    std::optional<std::string> retry_;
    std::string deferred_;
};
} // namespace lume::remake::desktop_defaults
