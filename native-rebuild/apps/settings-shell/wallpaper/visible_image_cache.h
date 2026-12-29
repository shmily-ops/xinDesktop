#pragma once
#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

namespace lume::remake {
// The loader publishes immutable images. Weak keys never extend decoded pixel
// lifetimes. A budget miss still renders at full resolution, just uncached.
template<class Image, class Resource>
class VisibleImageCache {
    struct Entry {
        std::weak_ptr<const Image> source;
        Resource resource;
        std::size_t bytes;
        bool used;
    };
    std::vector<Entry> entries_;
    std::size_t bytes_ = 0;
    const void* target_ = nullptr;
public:
    static constexpr std::size_t Budget = 12u * 1024u * 1024u;
    void Clear() {
        entries_.clear();
        bytes_ = 0;
        target_ = nullptr;
    }
    void Begin(const void* target) {
        if (target != target_) Clear();
        target_ = target;
        for (auto& entry : entries_) entry.used = false;
    }
    template<class Create>
    Resource Get(const std::shared_ptr<const Image>& image, std::size_t bytes, Create create) {
        for (auto& entry : entries_) {
            if (entry.source.lock() == image) {
                entry.used = true;
                return entry.resource;
            }
        }
        auto resource = create();
        if (resource && bytes <= Budget - bytes_ && entries_.size() < 64) {
            entries_.push_back({image, resource, bytes, true});
            bytes_ += bytes;
        }
        return resource;
    }
    void End() {
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [this](const Entry& entry) {
            if (entry.used && !entry.source.expired()) return false;
            bytes_ -= entry.bytes;
            return true;
        }), entries_.end());
    }
};
} // namespace lume::remake
