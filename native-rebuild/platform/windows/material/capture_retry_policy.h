#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <unordered_map>

namespace capture_retry {

inline bool ShouldBackoffDesktopCapture(bool desktopHost, std::string_view stage,
    std::int32_t error) noexcept {
  return desktopHost && stage == "CreateForWindow" &&
      static_cast<std::uint32_t>(error) == 0x80070057u;  // E_INVALIDARG
}

// Failure backoff belongs to a capture identity, not to the short-lived
// Capture object. The registry synchronizes access to this policy.
struct CaptureRetryIdentity {
  std::uintptr_t hwnd = 0;
  std::uint32_t processId = 0;
  std::uint64_t graphicsDevice = 0;

  friend bool operator==(const CaptureRetryIdentity& left, const CaptureRetryIdentity& right) noexcept {
    return left.hwnd == right.hwnd && left.processId == right.processId &&
        left.graphicsDevice == right.graphicsDevice;
  }
};

struct CaptureRetryIdentityHash {
  std::size_t operator()(const CaptureRetryIdentity& identity) const noexcept {
    std::size_t value = static_cast<std::size_t>(identity.hwnd);
    value ^= static_cast<std::size_t>(identity.processId) + 0x9e3779b9u + (value << 6) + (value >> 2);
    value ^= static_cast<std::size_t>(identity.graphicsDevice) + 0x9e3779b9u + (value << 6) + (value >> 2);
    return value;
  }
};

class CaptureRetryPolicy {
 public:
  using Time = std::uint64_t;

  static constexpr Time kIntervalsMs[] = {1000, 2000, 4000, 8000};

  bool IsCoolingDown(const CaptureRetryIdentity& identity, Time now, Time* retryAt = nullptr) const noexcept {
    const auto found = failures_.find(identity);
    if (found == failures_.end()) return false;
    if (retryAt) *retryAt = found->second.retryAt;
    return now < found->second.retryAt;
  }

  Time RecordFailure(const CaptureRetryIdentity& identity, Time now) {
    auto& state = failures_[identity];
    if (state.count < sizeof(kIntervalsMs) / sizeof(kIntervalsMs[0])) ++state.count;
    const auto interval = kIntervalsMs[state.count - 1];
    state.retryAt = now + interval;
    return state.retryAt;
  }

  void RecordSuccess(const CaptureRetryIdentity& identity) noexcept {
    failures_.erase(identity);
  }

  void ForgetWindow(std::uintptr_t hwnd) noexcept {
    for (auto found = failures_.begin(); found != failures_.end();) {
      if (found->first.hwnd == hwnd) found = failures_.erase(found);
      else ++found;
    }
  }

  void ForgetIdentity(const CaptureRetryIdentity& identity) noexcept {
    failures_.erase(identity);
  }

  void ForgetOtherIdentities(const CaptureRetryIdentity& identity) noexcept {
    for (auto found = failures_.begin(); found != failures_.end();) {
      if (found->first.hwnd == identity.hwnd && !(found->first == identity))
        found = failures_.erase(found);
      else ++found;
    }
  }

  template<class Predicate>
  void RemoveIf(Predicate&& shouldRemove) {
    for (auto found = failures_.begin(); found != failures_.end();) {
      if (shouldRemove(found->first)) found = failures_.erase(found);
      else ++found;
    }
  }

  std::size_t FailureCount(const CaptureRetryIdentity& identity) const noexcept {
    const auto found = failures_.find(identity);
    return found == failures_.end() ? 0 : found->second.count;
  }

 private:
  struct Failure {
    std::size_t count = 0;
    Time retryAt = 0;
  };

  std::unordered_map<CaptureRetryIdentity, Failure, CaptureRetryIdentityHash> failures_;
};

}  // namespace capture_retry
